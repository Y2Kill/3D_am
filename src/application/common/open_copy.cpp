#include "copy_store.hpp"
#include "am/storage/fs/publish.hpp"
#include <algorithm>

namespace am::application::copies {
namespace detail {
Copy inspect(const Store& store, const Json& j, std::stop_token stop, bool reopen, const Tree* settled) {
  auto c = store.describe(j);
  auto tree = settled ? *settled : store.scan(c.id);
  auto plan = expected(j);
  auto preparing = c.phase == "preparing";
  if (preparing && (tree.directories != plan.directories || tree.files.size() != plan.files.size())) changed();
  for (auto& f : c.files) {
    if (!tree.files.contains(f.relative)) {
      if (preparing) changed();
      c.warnings.push_back(f.relative);
    }
  }
  c.files.clear();
  for (const auto& [name, info] : tree.files) {
    check(stop);
    auto file = take(paths::open_source(c.directory / path(name),false));
    if (file->identity() != info) changed();
    auto sha = reopen ? check_references(*file,name,stop) : hash(*file,stop);
    auto role = std::string("neighbor");
    for (const auto& row : j.at("files")) {
      if (text(row,"path") == name) {
        role = text(row,"role");
        if (preparing && info.size != plan.files.at(name).size) changed();
        break;
      }
    }
    if (preparing && (role == "neighbor" || !matches(j,name,sha))) changed();
    c.files.push_back({name,role,sha,info,!matches(j,name,sha)});
  }
  if (store.scan(c.id) != tree) changed();
  return c;
}

static Copy finish(const Store& store, Json& j, std::stop_token stop, bool reopen, const Options& options) {
  auto issued = expected(j);
  auto settled = stable(store,options,text(j,"id"),stop,reopen ? &issued : nullptr);
  auto c = inspect(store,j,stop,reopen,&settled);
  if (c.phase == "preparing") {
    for (auto& row : j.at("files"))
      for (const auto& file : c.files)
        if (text(row,"path") == file.relative) row["identity"] = stamp(file.identity);
    j["phase"] = c.phase = "ready";
    if (!reopen) store.save(j);
  }
  return c;
}
// Repair free names only. The sole exception is a verified, already saved
// main file. Stage its replacement before attempting exclusive retirement.
static Copy reopen(const Store& store, const Options& options, Json& j,
                   const repository::AssetSnapshot& snap, std::stop_token stop) {
  auto c = finish(store,j,stop,true,options);
  std::string current;
  for (const auto& f : snap.manifest().known().at("files"))
    if (text(f,"id") == c.base.file_id) current = text(f,"sha256");
  c.conflict = current != c.base.sha256;
  auto main = std::find_if(c.files.begin(),c.files.end(),[](const File& f) { return f.role == "main"; });
  const bool missing = main == c.files.end();
  if (current.empty()) {
    if (missing) changed();
    return c;
  }
  bool saved = std::none_of(c.files.begin(),c.files.end(),[](const File& f) { return f.changed; });
  bool replace = !missing && main->sha256 != current && saved && c.pending_job.empty();
  auto issued = expected(j);
  auto absent = [&](const std::string& name) {
    return std::none_of(c.files.begin(),c.files.end(),[&](const File& f) { return f.relative == name; });
  };
  if (!replace && !missing && std::none_of(issued.files.begin(),issued.files.end(),
      [&](const auto& item) { return absent(item.first); })) return c;

  auto selection = plan(snap,{c.base.file_id,current},stop);
  auto folder_pin = pin(c.directory);
  if (binding(c.directory) != j.at("directory")) unsafe();
  auto& rows = j.at("files");
  for (const auto& member : selection.files) {
    const bool primary = member.role == "main";
    if (primary && !missing && !replace) continue;
    const auto name = primary ? text(rows.front(),"path") : member.relative;
    if (!primary && !absent(name)) continue;
    auto target = c.directory / path(name);
    auto parent = pin(target.parent_path(),true);
    auto before_publish = [&](std::string_view step) {
      point(options,step);
      if (primary && replace) store.retire_main(j,main->sha256,stop);
    };
    Identity info;
    try {
      info = extract(snap,member,*selection.budget,store.records,target,stop,before_publish);
    } catch (const Error& e) {
      if (e.code == Errc::locked && primary && replace) {
        c.issue = e;
        return c;
      }
      if (primary || e.code != Errc::corrupt_data || present(target)) throw;
      c.warnings.push_back(name);
      continue;
    }
    point(options,"published");
    Json row{{"role",member.role},{"id",member.id},{"path",name},{"sha256",member.sha},{"identity",stamp(info)}};
    auto it = std::find_if(rows.begin(),rows.end(),[&](const Json& f) { return text(f,"path") == name; });
    if (it == rows.end()) rows.push_back(row);
    else *it = row;
    if (primary) {
      j["revision"] = snap.revision();
      c.revision = snap.revision();
      c.base.sha256 = current;
      c.conflict = false;
    }
    File issued_file{name,member.role,member.sha,info};
    if (primary && replace) *main = issued_file;
    else c.files.push_back(issued_file);
    std::erase(c.warnings,name);
  }
  c.warnings.insert(c.warnings.end(),selection.warnings.begin(),selection.warnings.end());
  auto actual = store.scan(c.id);
  if (actual.files.size() != c.files.size()) changed();
  for (const auto& f : c.files)
    if (!actual.files.contains(f.relative) || actual.files.at(f.relative) != f.identity) changed();
  return c;
}
}  // namespace detail
using namespace detail;
Result<std::vector<Copy>> list(const Options& options) {
  return guard<std::vector<Copy>>([&] {
    Store store(options,false);
    std::vector<Copy> all;
    for (const auto& id : store.ids()) {
      auto item = guard<Copy>([&] { return store.describe(store.read(id)); });
      if (item) all.push_back(std::move(*item));
      else {
        Copy unknown;
        unknown.id = id;
        unknown.directory = store.files / path(id);
        unknown.issue = item.error();
        all.push_back(std::move(unknown));
      }
    }
    return all;
  });
}
Result<Copy> recover(const Options& options, std::string id, std::stop_token stop) {
  return guard<Copy>([&] {
    Store store(options,true);
    auto j = store.read(id);
    return finish(store,j,stop,false,options);
  });
}
Result<void> check_batch(const Options& options, library::Library& lib, const repository::AssetRef& ref,
                         const std::vector<repository::FileVersion>& targets, const std::vector<Copy>& previous,
                         BatchCheck& result, std::stop_token stop, std::optional<std::uintmax_t> available) {
  return guard<void>([&]() -> Result<void> {
    check(stop);
    Store store(options,true);
    if (lib.config().library_id != ref.library_id || targets.empty()) changed();
    auto snap = take(lib.assets().snapshot(ref,true));
    std::map<std::string,std::string> versions;
    for (const auto& f : snap.manifest().known().at("files"))
      versions.emplace(text(f,"id"),text(f,"sha256"));
    auto left = available.value_or(fs::space(paths::native(store.files)).available);
    result.reuse = previous.size() == targets.size();
    for (std::size_t i = 0; i < targets.size(); ++i) {
      result.index = i;
      check(stop);
      const auto& target = targets[i];
      if (versions[target.file_id] != target.sha256) changed();
      auto existing = store.find(lib.root(),ref,target.file_id);
      Tree tree;
      bool refresh = false;
      if (existing) {
        const auto copy = store.describe(*existing);
        tree = store.scan(copy.id);
        refresh = copy.base.sha256 != target.sha256;
        if (result.reuse) {
          const auto& prior = previous[i];
          result.reuse = copy.phase == "ready" && prior.id == copy.id && prior.directory == copy.directory &&
                         prior.library_root == lib.root() && prior.base.sha256 == copy.base.sha256 &&
                         prior.opened == copy.opened && prior.pending_job == copy.pending_job &&
                         tree.files.size() == prior.files.size();
          for (const auto& f : prior.files) {
            if (!result.reuse) break;
            auto it = tree.files.find(f.relative);
            result.reuse = it != tree.files.end() && it->second == f.identity;
            if (!result.reuse) break;
            auto ext = utf8(path(f.relative).extension());
            for (auto& c : ext) if (c >= 'A' && c <= 'Z') c = char(c + ('a' - 'A'));
            if (ext == ".obj" || ext == ".mtl") {
              auto file = take(paths::open_source(copy.directory / path(f.relative),false));
              if (file->identity() != f.identity || check_references(*file,f.relative,stop) != f.sha256)
                result.reuse = false;
            }
          }
        }
        if (result.reuse || (!refresh && std::ranges::all_of(copy.files,[&](const File& f) {
              return tree.files.contains(f.relative);
            }))) continue;
      } else result.reuse = false;
      // Count each missing member in its own working directory. Dependencies
      // shared by two selected OBJs will be written twice.
      auto selection = plan(snap,target,stop);
      for (const auto& member : selection.files) {
        if (tree.files.contains(member.relative) && !(refresh && member.role == "main")) continue;
        if (member.size > left) throw problem(Errc::insufficient_space,"am.insufficient_space");
        left -= member.size;
      }
    }
    return {};
  });
}

Result<Copy> open(const Options& options, library::Library& lib, const repository::AssetRef& ref,
                  const repository::FileVersion& target, std::string app, std::stop_token stop) {
  return guard<Copy>([&] {
    check(stop);
    Store store(options,true);
    if (ref.library_id != lib.config().library_id) changed();
    auto snap = take(lib.assets().snapshot(ref,true));
    auto existing = store.find(lib.root(),ref,target.file_id);
    // Retry a cancelled preparation only if nothing has ever been published
    // at the target names and there are no unrecognized entries.
    const bool retry = existing && existing->at("phase") == "preparing" &&
                       store.scan(text(*existing,"id")) == Tree{};
    if (existing && !retry) {
      auto& j = *existing;
      j["opened"] = now();
      j["application"] = app;
      auto result = guard<Copy>([&] { return reopen(store,options,j,snap,stop); });
      if (!result) {
        if (result.error().code != Errc::locked || j.at("phase") != "ready") throw result.error();
        auto blocked = store.describe(j);
        blocked.issue = result.error();
        return blocked;
      }
      store.save(j);
      return std::move(*result);
    }
    auto selection = plan(snap,target,stop);
    auto id = retry ? text(*existing,"id") : Uuid::v4().to_string();
    auto folder = store.folder(id);
    if (!retry && !fs::create_directory(paths::native(folder))) unsafe();
    auto folder_pin = pin(folder);
    take(storage::fs::sync_directory(store.files));
    Json j{{"version",1},{"id",id},{"directory",binding(folder)},{"phase","preparing"},
           {"library",ref.library_id},{"root",utf8(lib.root())},{"asset",ref.asset_id},
           {"file",target.file_id},{"revision",snap.revision()},{"application",app},{"opened",now()},
           {"files",Json::array()},{"warnings",selection.warnings},{"pending",nullptr},{"accepted",Json::array()}};
    for (const auto& member : selection.files)
      j["files"].push_back({{"role",member.role},{"id",member.id},{"path",member.relative},{"sha256",member.sha},
                           {"identity",stamp({0,0,member.size,0})}});
    store.save(j,!retry);
    point(options,"preparing");
    for (const auto& member : selection.files) {
      auto target_path = folder / path(member.relative);
      auto parent = pin(target_path.parent_path(),true);
      auto& rows = j.at("files");
      auto it = std::find_if(rows.begin(),rows.end(),[&](const Json& f) { return text(f,"path") == member.relative; });
      try {
        auto info = extract(snap,member,*selection.budget,store.records,target_path,stop,options.point);
        (*it)["identity"] = stamp(info);
        point(options,"published");
      } catch (const Error& e) {
        if (member.role == "main" || e.code != Errc::corrupt_data || present(target_path)) throw;
        j.at("warnings").push_back(member.relative);
        rows.erase(it);
      }
    }
    check(stop);
    if (store.scan(id).files != expected(j).files) changed();
    j["phase"] = "ready";
    store.save(j);
    point(options,"ready");
    return store.describe(j);
  });
}
Result<std::size_t> cleanup(const Options& options, std::stop_token stop) {
  return guard<std::size_t>([&]() -> std::size_t {
    // Opening the store for writing creates its folders. Leave an unused state root alone.
    if (!options.safe_mode && !present(options.state / "open")) return 0;
    Store store(options,true);
    std::size_t removed = 0;
    store.collect_temps(stop);
    for (const auto& id : store.ids()) {
      check(stop);
      auto result = guard<bool>([&] {
        auto j = store.read(id);
        if (j.at("phase") != "ready" || !j.at("pending").is_null() ||
            now() - j.at("opened").get<std::int64_t>() < options.retention.count()) return false;
        point(options,"before_cleanup");
        store.remove(j,stop);
        return true;
      });
      if (result && *result) ++removed;
    }
    check(stop);
    return removed;
  });
}
Result<void> discard(const Options& options, std::string id, std::string relative,
                     std::string sha, std::stop_token stop) {
  return guard<void>([&]() -> Result<void> {
    if (!safe(relative) || relative.empty() || !digest(sha)) unsafe();
    Store store(options,true);
    auto j = store.read(id);
    store.remove(j,stop,relative,sha);
    return {};
  });
}
}  // namespace am::application::copies
