#include "copy_store.hpp"
#include "am/storage/asset_zip/sink.hpp"
#include "am/storage/fs/publish.hpp"
#include "am/foundation/unicode.hpp"

#include <algorithm>
#ifdef _WIN32
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace am::application::copies::detail {
std::int64_t now() {
  return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
}
void require_write(const Options& o) {
  if (o.safe_mode) throw problem(Errc::read_only, "am.library.storage_read_only");
}
void point(const Options& o, std::string_view name) { if (o.point) o.point(name); }
bool digest(std::string_view s) {
  return s.size() == 64 && s.find_first_not_of("0123456789abcdef") == s.npos;
}
std::string text(const Json& j, const char* key) { return j.at(key).get<std::string>(); }
Json stamp(Identity i) {
  return {{"volume",i.volume},{"file",i.file},{"size",i.size},{"mtime_ns",i.mtime_ns}};
}
Identity identity(const Json& j) {
  for (auto key : {"volume","file","size"}) if (!j.at(key).is_number_unsigned()) invalid();
  if (!j.at("mtime_ns").is_number_integer()) invalid();
  return {j.at("volume").get<U64>(), j.at("file").get<U64>(), j.at("size").get<U64>(),
          j.at("mtime_ns").get<std::int64_t>()};
}
bool matches(const Json& j, std::string_view relative, std::string_view sha) {
  for (const auto& f : j.at("files"))
    if (text(f,"path") == relative && text(f,"sha256") == sha) return true;
  for (const auto& f : j.at("accepted"))
    if (text(f,"path") == relative && text(f,"sha256") == sha) return true;
  return false;
}
bool present(const Path& p) {
  std::error_code ec;
  auto status = fs::symlink_status(paths::native(p), ec);
  if (status.type() == fs::file_type::not_found) return false;
  if (ec) busy();
  return true;
}

#ifdef _WIN32
using Handle = std::shared_ptr<void>;
Handle handle(HANDLE h) {
  if (h == INVALID_HANDLE_VALUE) busy();
  return Handle(h, [](HANDLE f) { CloseHandle(f); });
}
#else
struct Handle {
  int fd = -1;
  ~Handle() { if (fd != -1) ::close(fd); }
  Handle() = default;
  Handle(const Handle&) = delete;
  Handle& operator=(const Handle&) = delete;
};
#endif
struct Directory {
  Pin parent;
  Handle h;
  U64 volume = 0, file = 0;
};
Pin pin(const Path& path, bool create) {
  if (!path.is_absolute()) unsafe();
  Pin parent;
  auto current = path.root_path();
#ifndef _WIN32
  parent = std::make_shared<Directory>();
  parent->h.fd = ::open("/", O_RDONLY | O_DIRECTORY | O_CLOEXEC);
  if (parent->h.fd == -1) unsafe();
#endif
  for (const auto& part : path.relative_path()) {
    if (part.empty()) continue;
    if (part == "." || part == "..") unsafe();
    current /= part;
    auto dir = std::make_shared<Directory>();
    dir->parent = parent;
#ifdef _WIN32
    auto name = paths::native(current);
    if (create && !CreateDirectoryW(name.c_str(), nullptr) && GetLastError() != ERROR_ALREADY_EXISTS) busy();
    dir->h = handle(CreateFileW(name.c_str(), FILE_LIST_DIRECTORY | FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE,
                             nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
    BY_HANDLE_FILE_INFORMATION info{};
    if (!GetFileInformationByHandle(dir->h.get(), &info) || !(info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) ||
        (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) unsafe();
    dir->volume = info.dwVolumeSerialNumber;
    dir->file = (U64(info.nFileIndexHigh) << 32) | info.nFileIndexLow;
#else
    if (create && ::mkdirat(parent->h.fd, part.c_str(), 0700) && errno != EEXIST) busy();
    dir->h.fd = ::openat(parent->h.fd, part.c_str(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    struct stat info{};
    if (dir->h.fd == -1 || ::fstat(dir->h.fd, &info)) unsafe();
    dir->volume = info.st_dev;
    dir->file = info.st_ino;
#endif
    parent = std::move(dir);
  }
  if (!parent) unsafe();
  return parent;
}
Json binding(const Path& folder) {
  auto dir = pin(folder);
  return {{"volume",dir->volume},{"file",dir->file}};
}

Store::Store(const Options& options, bool mutate) : root(options.state / "open"),
    records(root / "records"), files(root / "files") {
  if (mutate) require_write(options);
  if (!root.is_absolute()) unsafe();
  if (!mutate && !present(root)) return;
  root_pin = pin(root, mutate);
#ifdef _WIN32
  if (mutate) {
    // One transient writer lock for the entire state root, never a copy marker.
    lock = handle(CreateFileW(paths::native(root / ".lock").c_str(), GENERIC_READ, 0, nullptr,
                              OPEN_ALWAYS, FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
  }
#else
  if (mutate && ::flock(root_pin->h.fd, LOCK_EX | LOCK_NB)) busy();
#endif
  if (mutate || present(records)) records_pin = pin(records, mutate);
  if (mutate || present(files)) files_pin = pin(files, mutate);
}
std::set<std::string> Store::ids() const {
  std::set<std::string> ids;
  if (records_pin) take(paths::visit_directory(records, [&](const Path& name) {
    if (name.extension() == ".json") ids.insert(utf8(name.stem()));
  }));
  if (files_pin) take(paths::visit_directory(files, [&](const Path& name) { ids.insert(utf8(name)); }));
  return ids;
}
Path Store::folder(const std::string& id) const {
  if (!Uuid::parse_canonical(id)) invalid();
  return files / id;
}
namespace {
void validate(const Json& j, const std::string& id) {
  if (j.at("version") != 1 || text(j,"id") != id || !Uuid::parse_canonical(id) ||
      !Uuid::parse_canonical(text(j,"library")) || !Uuid::parse_canonical(text(j,"asset")) ||
      !Uuid::parse_canonical(text(j,"file")) || !path(text(j,"root")).is_absolute() ||
      !j.at("revision").is_number_unsigned() || !j.at("application").is_string() ||
      !j.at("opened").is_number_integer() || j.at("opened").get<std::int64_t>() <= 0 ||
      !j.at("accepted").is_array() || !j.at("warnings").is_array() ||
      !j.at("files").is_array() || j.at("files").empty() ||
      !(j.at("phase") == "ready" || j.at("phase") == "preparing")) invalid();
  for (auto field : {"volume", "file"}) if (!j.at("directory").at(field).is_number_unsigned()) invalid();
  for (const auto& warning : j.at("warnings")) if (!warning.is_string()) invalid();
  if (!j.at("pending").is_null() && !Uuid::parse_canonical(text(j.at("pending"),"job"))) invalid();
  std::set<std::string> names;
  for (const auto& f : j.at("files")) {
    auto name = text(f,"path");
    auto role = text(f,"role");
    if (!safe(name) || !names.insert(unicode::path_collision_key(name)).second ||
        !digest(text(f,"sha256")) || !Uuid::parse_canonical(text(f,"id"))) invalid();
    if (names.size() == 1) {
      if (role != "main" || f.at("id") != j.at("file")) invalid();
    } else if (role != "mtl" && role != "texture") invalid();
    (void)identity(f.at("identity"));
  }
  for (const auto& f : j.at("accepted")) {
    if (!safe(text(f,"path")) || !digest(text(f,"sha256"))) invalid();
    (void)identity(f.at("identity"));
  }
}
std::string read_text(const Path& file) {
  auto source = take(paths::open_source(file, false));
  auto size = source->identity().size;
  if (!size || size > std::string{}.max_size()) invalid();
  std::string bytes(static_cast<std::size_t>(size), '\0');
  auto span = std::as_writable_bytes(std::span(bytes));
  while (!span.empty()) {
    auto n = take(source->read_at(size - span.size(), span));
    if (!n) invalid();
    span = span.subspan(n);
  }
  return bytes;
}
}
Json Store::read(const std::string& id) const {
  auto dir = folder(id);
  auto j = Json::parse(read_text(records / (id + ".json")));
  validate(j, id);
  if (binding(dir) != j.at("directory")) unsafe();
  return j;
}
std::optional<Json> Store::find(const Path& current, const repository::AssetRef& asset,
                                const std::string& file) const {
  std::optional<Json> exact;
  std::vector<Json> others;
  for (const auto& id : ids()) {
    auto entry = guard<Json>([&] { return read(id); });
    if (!entry || text(*entry,"library") != asset.library_id || text(*entry,"asset") != asset.asset_id ||
        text(*entry,"file") != file) continue;
    if (path(text(*entry,"root")) == current) {
      if (exact) changed();
      exact = std::move(*entry);
    } else others.push_back(std::move(*entry));
  }
  if (exact) return exact;
  // Reading the marker must not start recovery or acquire another library writer.
  std::optional<Json> moved;
  for (auto& entry : others) {
    auto old = path(text(entry,"root"));
    if (present(old)) {
      auto pinned = pin(old);
      auto config = old / "am-library.toml";
      if (!fs::equivalent(paths::native(old),paths::native(current)) && present(config) &&
          take(library::Library::parse_config(read_text(config))).library_id == asset.library_id) continue;
    }
    if (moved) changed();
    entry["root"] = utf8(current);
    moved = std::move(entry);
  }
  return moved;
}
void Store::save(const Json& j, bool first) const {
  auto id = text(j,"id");
  validate(j,id);
  if (binding(folder(id)) != j.at("directory")) unsafe();
  auto temp = records / (Uuid::v4().to_string() + ".tmp");
  auto record = records / (id + ".json");
  auto data = j.dump();
  auto sink = take(asset_zip::file_sink(temp));
  try {
    take(sink->write_at(0,std::as_bytes(std::span(data))));
    take(sink->flush());
    take(sink->close());
    if (first) {
      if (!take(storage::fs::publish_no_replace(temp, record)).durable)
        throw storage::fs::publish_not_durable_warning(record);
    } else {
      (void)read(id);
#ifdef _WIN32
      if (!MoveFileExW(paths::native(temp).c_str(), paths::native(record).c_str(),
                       MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) busy();
#else
      if (::renameat(records_pin->h.fd, temp.filename().c_str(), records_pin->h.fd, record.filename().c_str())) busy();
      take(storage::fs::sync_directory(records));
#endif
    }
  } catch (...) {
    (void)sink->discard();
    throw;
  }
}
Copy Store::describe(const Json& j) const {
  Copy c;
  c.id = text(j,"id");
  c.phase = text(j,"phase");
  c.directory = folder(c.id);
  c.library_root = path(text(j,"root"));
  c.asset = {text(j,"library"),text(j,"asset")};
  c.base = {text(j,"file"),text(j.at("files").front(),"sha256")};
  c.application_id = text(j,"application");
  c.opened = j.at("opened").get<std::int64_t>();
  c.revision = j.at("revision").get<U64>();
  c.warnings = j.at("warnings").get<std::vector<std::string>>();
  if (!j.at("pending").is_null()) {
    c.pending_job = text(j.at("pending"),"job");
    c.pending_action = text(j.at("pending"),"action");
    c.pending_path = text(j.at("pending"),"path");
  }
  for (const auto& f : j.at("files"))
    c.files.push_back({text(f,"path"),text(f,"role"),text(f,"sha256"),identity(f.at("identity"))});
  return c;
}
Tree expected(const Json& j) {
  Tree tree;
  for (const auto& f : j.at("files")) {
    auto name = text(f,"path");
    tree.files.emplace(name,identity(f.at("identity")));
    for (auto parent = path(name).parent_path(); !parent.empty(); parent = parent.parent_path())
      tree.directories.insert(utf8(parent));
  }
  return tree;
}
Tree Store::scan(const std::string& id) const {
  Tree tree;
  auto dir = folder(id);
  std::vector<Path> todo{Path{}};
  while (!todo.empty()) {
    auto prefix = todo.back();
    todo.pop_back();
    take(paths::visit_directory(dir / prefix, [&](const Path& leaf) {
      auto relative = prefix / leaf;
      auto name = utf8(relative);
      if (!safe(name)) unsafe();
      auto info = take(paths::node_info(dir / relative));
      if (info.reparse_tag || info.cloud_placeholder) unsafe();
      if (info.kind == paths::NodeKind::directory) {
        tree.directories.insert(name);
        todo.push_back(relative);
      } else if (info.kind == paths::NodeKind::file) {
        tree.files.emplace(name,take(paths::open_source(dir / relative, false))->identity());
      } else unsafe();
    }));
  }
  return tree;
}

namespace {
// Hold every candidate until the entire tree has passed verification. A
// Windows path must never be reopened for deletion after checking its hash.
class Candidate {
  Path file;
  Pin parent;
  Handle h;
#ifndef _WIN32
  struct stat before{};
#endif
 public:
  explicit Candidate(Path p) : file(std::move(p)), parent(pin(file.parent_path())) {
#ifdef _WIN32
    h = handle(CreateFileW(paths::native(file).c_str(), GENERIC_READ | DELETE, 0, nullptr, OPEN_EXISTING,
                           FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_SEQUENTIAL_SCAN, nullptr));
    BY_HANDLE_FILE_INFORMATION info{};
    if (!GetFileInformationByHandle(h.get(), &info) || info.nNumberOfLinks != 1 ||
        (info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT |
                                 FILE_ATTRIBUTE_READONLY))) unsafe();
    alignas(FILE_STREAM_INFO) std::array<std::byte, sizeof(FILE_STREAM_INFO) + 32> streams{};
    if (!GetFileInformationByHandleEx(h.get(), FileStreamInfo, streams.data(), static_cast<DWORD>(streams.size()))) unsafe();
    auto stream = reinterpret_cast<const FILE_STREAM_INFO*>(streams.data());
    if (stream->NextEntryOffset || stream->StreamNameLength != 7 * sizeof(wchar_t) ||
        std::wstring_view(stream->StreamName, 7) != L"::$DATA") unsafe();
#else
    h.fd = ::openat(parent->h.fd, file.filename().c_str(), O_RDONLY | O_NONBLOCK | O_NOFOLLOW | O_CLOEXEC);
    if (h.fd < 0 || ::fstat(h.fd, &before) || !S_ISREG(before.st_mode) || before.st_nlink != 1) unsafe();
#endif
  }
  std::string sum(std::stop_token stop) const {
    auto sha = take(asset_zip::Sha256::create());
    std::array<std::byte, 65536> block;
    for (;;) {
      check(stop);
#ifdef _WIN32
      DWORD n = 0;
      if (!ReadFile(h.get(),block.data(),static_cast<DWORD>(block.size()),&n,nullptr)) busy();
#else
      auto n = ::read(h.fd,block.data(),block.size());
      if (n < 0) busy();
#endif
      if (!n) break;
      take(sha.update(Bytes(block).first(static_cast<std::size_t>(n))));
    }
    return hex(take(sha.finish()));
  }
  void recheck() const {
#ifndef _WIN32
    struct stat after{};
    if (::fstatat(parent->h.fd,file.filename().c_str(),&after,AT_SYMLINK_NOFOLLOW) ||
        after.st_dev != before.st_dev || after.st_ino != before.st_ino || after.st_nlink != 1 ||
        after.st_size != before.st_size || after.st_ctim.tv_sec != before.st_ctim.tv_sec ||
        after.st_ctim.tv_nsec != before.st_ctim.tv_nsec) changed();
#endif
  }
  void erase() {
#ifdef _WIN32
    FILE_DISPOSITION_INFO info{TRUE};
    if (!SetFileInformationByHandle(h.get(),FileDispositionInfo,&info,sizeof(info))) busy();
#else
    recheck();
    if (::unlinkat(parent->h.fd,file.filename().c_str(),0)) busy();
#endif
  }
};

void exact(const Path& dir, const Tree& tree) {
  std::size_t count = 0;
  auto visit = [&](const Path& prefix) {
    take(paths::visit_directory(dir / prefix, [&](const Path& leaf) {
      auto name = utf8(prefix / leaf);
      if (!tree.files.contains(name) && !tree.directories.contains(name)) changed();
      ++count;
    }));
  };
  visit({});
  for (const auto& sub : tree.directories) visit(path(sub));
  if (count != tree.files.size() + tree.directories.size()) changed();
}
}
void Store::collect_temps(std::stop_token stop) const {
  // The caller holds the same writer lock as extraction and record publication.
  std::vector<Path> temps;
  take(paths::visit_directory(records,[&](const Path& leaf) {
    check(stop);
    if ((leaf.extension() == ".part" || leaf.extension() == ".tmp") &&
        Uuid::parse_canonical(utf8(leaf.stem()))) temps.push_back(records / leaf);
  }));
  for (const auto& file : temps) {
    check(stop);
    (void)guard<void>([&]() -> Result<void> {
      auto info = take(paths::node_info(file));
      if (info.kind == paths::NodeKind::file && !info.reparse_tag && !info.cloud_placeholder)
        Candidate(file).erase();
      return {};
    });
  }
}
void Store::retire_main(const Json& j, std::string_view sha, std::stop_token stop) const {
  auto dir = folder(text(j,"id"));
  auto name = text(j.at("files").front(),"path");
  if (j.at("phase") != "ready" || !j.at("pending").is_null() || !matches(j,name,sha)) changed();
  Candidate old(dir / path(name));
  if (binding(dir) != j.at("directory") || old.sum(stop) != sha) changed();
  check(stop);
  old.erase();
}
void Store::remove(const Json& j, std::stop_token stop, std::string_view single, std::string_view sha) const {
  if (!j.at("pending").is_null() || j.at("phase") != "ready") busy();
  auto id = text(j,"id");
  auto dir = folder(id);
  auto tree = expected(j);
  {
    auto pinned = pin(dir);
    if (binding(dir) != j.at("directory")) unsafe();
    std::vector<std::unique_ptr<Candidate>> candidates;
    if (single.empty()) {
      exact(dir,tree);
      for (const auto& [name, info] : tree.files) {
        auto f = std::make_unique<Candidate>(dir / path(name));
        if (!matches(j,name,f->sum(stop))) changed();
        candidates.push_back(std::move(f));
      }
      exact(dir,tree);
    } else {
      if (!safe(single) || !digest(sha) || !scan(id).files.contains(std::string(single))) unsafe();
      auto f = std::make_unique<Candidate>(dir / path(single));
      if (f->sum(stop) != sha) changed();
      candidates.push_back(std::move(f));
    }
    for (const auto& f : candidates) f->recheck();
    check(stop);
    for (const auto& f : candidates) f->erase();
  }
  // Only prune empty directories created for issued paths. An unexpected
  // entry keeps the record, including after a single-file discard.
  if (!single.empty() && !scan(id).files.empty()) return;
  for (auto it = tree.directories.rbegin(); it != tree.directories.rend(); ++it) {
    auto sub = dir / path(*it);
    if (present(sub)) {
      auto parent = pin(sub.parent_path());
      if (take(paths::node_info(sub)).kind != paths::NodeKind::directory) unsafe();
      take(storage::fs::remove_empty_directory(sub));
    }
  }
  if (binding(dir) != j.at("directory")) unsafe();
  take(storage::fs::remove_empty_directory(dir));
  fs::remove(paths::native(records / (id + ".json")));
}
}  // namespace am::application::copies::detail
