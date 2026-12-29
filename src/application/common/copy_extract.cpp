#include "copy_internal.hpp"
#include "am/domain/manifest/original_paths.hpp"
#include "am/foundation/unicode.hpp"
#include "am/storage/asset_zip/sink.hpp"
#include "am/storage/fs/publish.hpp"

#include <algorithm>
#include <charconv>
#include <map>
#include <set>

namespace am::application::copies::detail {
std::string hex(const asset_zip::Sha256Digest& digest) {
  std::string out;
  constexpr char digits[] = "0123456789abcdef";
  for (auto b : digest) {
    auto n = std::to_integer<unsigned>(b);
    out += digits[n >> 4];
    out += digits[n & 15];
  }
  return out;
}
void verified(const asset_zip::ZipArchive& zip, std::size_t index, const Json& file,
              asset_zip::ReadBudget& budget, std::stop_token stop, const Observer& consume) {
  auto stream = take(zip.open_entry(index, budget, true));
  std::array<std::byte, 65536> block;
  for (;;) {
    check(stop);
    auto n = take(stream.read(block));
    if (!n) break;
    consume(Bytes(block).first(n));
  }
  auto result = stream.verification();
  const auto& size = file.at("size_bytes").get_ref<const std::string&>();
  U64 expected = 0;
  auto parsed = std::from_chars(size.data(), size.data() + size.size(), expected);
  if (!result || !result->sha256 || parsed.ec != std::errc{} || parsed.ptr != size.data() + size.size() ||
      result->size != expected || hex(*result->sha256) != file.at("sha256").get_ref<const std::string&>())
    throw Error::make(Errc::corrupt_data, "Asset operation failed", file.at("id").get<std::string>())
        .in("application.asset").id("am.app.extract_hash_mismatch");
}
std::string hash(const paths::OpenedFile& file, std::stop_token stop, const Observer& observe) {
  auto sha = take(asset_zip::Sha256::create());
  std::array<std::byte, 65536> block;
  const auto size = file.identity().size;
  for (U64 offset = 0; offset < size;) {
    check(stop);
    const auto n = take(file.read_at(offset, block));
    if (!n) changed();
    const auto bytes = Bytes(block).first(n);
    take(sha.update(bytes));
    if (observe) observe(bytes);
    offset += n;
  }
  return hex(take(sha.finish()));
}

namespace {
std::string lower(std::string s) {
  for (char& c : s) if (c >= 'A' && c <= 'Z') c = char(c + ('a' - 'A'));
  return s;
}
bool dangerous(std::string name) {
  static const std::set<std::string> blocked{
      "exe","msi","bat","cmd","ps1","vbs","js","lnk","scr","reg","url","com","hta","pif",
      "wsf","cpl","msp","jar","desktop","sh","py","dll"};
  name = lower(name.substr(name.rfind('/') + 1));
  for (auto pos = name.find('.'); pos != name.npos;) {
    const auto next = name.find('.', pos + 1);
    if (blocked.contains(name.substr(pos + 1, next - pos - 1))) return true;
    pos = next;
  }
  return false;
}
bool executable(std::string_view s) {
  return s.starts_with("MZ") || s.starts_with("\x7f" "ELF") || s.starts_with("#!");
}
std::string_view trim(std::string_view s) {
  auto start = s.find_first_not_of(" \t\r");
  if (start == s.npos) return {};
  return s.substr(start, s.find_last_not_of(" \t\r") - start + 1);
}
bool numeric(std::string_view value) {
  double number{};
  const auto end = value.data() + value.size();
  auto r = std::from_chars(value.data(), end, number);
  return r.ec == std::errc{} && r.ptr == end;
}
using Words = std::vector<std::string>;
// Check even unrecognized options before attempting to resolve names. The
// editor will see the original text, including paths we cannot resolve.
void reject_remote(std::string_view text) {
  for (std::size_t i = 0; i < text.size(); ++i) {
    if (text[i] == '/' && i + 1 < text.size() && text[i + 1] == '/') unsafe();
    if (text[i] != ':') continue;
    auto begin = i;
    while (begin && std::string_view("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789+.-")
                         .find(text[begin - 1]) != text.npos) --begin;
    if (i == begin) continue;
    if (i == begin + 1 && i + 1 < text.size() && text[i + 1] == '/') continue; // Local drive.
    if ((text[begin] >= 'A' && text[begin] <= 'Z') || (text[begin] >= 'a' && text[begin] <= 'z')) unsafe();
  }
}
struct References {
  bool obj;
  std::function<void(const Words&)> found;
  std::string line{};
  bool skip = false, directive = false, in_word = false;
  char quoted = 0;
  std::size_t bom = 0;
  bool relevant(std::string_view key) const {
    if (obj) return key == "mtllib";
    return key.starts_with("map_") || key == "bump" || key == "disp" || key == "decal" ||
           key == "refl" || key == "norm";
  }
  void feed(Bytes block) {
    constexpr std::string_view marker = "\xef\xbb\xbf";
    for (auto b : block) {
      char c = static_cast<char>(b);
      if (bom < marker.size()) {
        if (c == marker[bom]) { ++bom; continue; }
        bom = marker.size();
      }
      if (c == '\n') { finish(); continue; }
      if (skip) continue;
      const bool space = c == ' ' || c == '\t' || c == '\r';
      if (!directive) {
        if (line.empty() && space) continue;
        if (space) {
          if (!relevant(line)) { skip = true; continue; }
          directive = true;
        } else {
          if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + ('a' - 'A'));
          line += c;
          if (!obj && line == "map_") { directive = true; in_word = true; }
          else if (line.size() > 6 || c == '#') skip = true;
          continue;
        }
      }
      if (!quoted && !in_word && c == '#') { skip = true; continue; }
      if (quoted && quoted == c) quoted = 0;
      else if (!in_word && (c == '"' || c == '\'')) quoted = c;
      in_word = quoted || !space;
      // Hypothesis: bound only directives that the editor may resolve.
      if (line.size() == 65536) unsafe();
      line += c;
    }
  }
  void finish() {
    skip = in_word = false;
    quoted = 0;
    if (!directive && !relevant(line)) { line.clear(); return; }
    directive = false;
    std::string text;
    text.swap(line);
    auto key_end = text.find_first_of(" \t\r");
    auto s = key_end == text.npos ? std::string_view{} : trim(std::string_view(text).substr(key_end));
    Words words;
    char quote = 0;
    std::string word;
    for (char c : s) {
      if (quote && c == quote) { quote = 0; continue; }
      if (!quote && (c == '"' || c == '\'') && word.empty()) { quote = c; continue; }
      if (!quote && (c == ' ' || c == '\t')) {
        if (!word.empty()) words.emplace_back(std::move(word));
        word.clear();
      } else word += c == '\\' ? '/' : c;
    }
    if (!word.empty()) words.emplace_back(std::move(word));
    for (const auto& token : words) reject_remote(token);
    if (!unicode::is_valid_utf8(s) || quote) words.clear();
    std::size_t i = 0;
    while (!obj && i < words.size() && words[i].starts_with("-")) {
      const auto opt = lower(words[i++]);
      if (opt == "-s" || opt == "-o" || opt == "-t") {
        const auto start = i;
        while (i < words.size() && i - start < 3 && numeric(words[i])) ++i;
        if (i == start) { words.clear(); break; }
      } else if (opt == "-mm") i += 2;
      else if (opt == "-bm" || opt == "-clamp" || opt == "-imfchan" || opt == "-type" ||
               opt == "-blendu" || opt == "-blendv" || opt == "-boost" || opt == "-texres" ||
               opt == "-cc" || opt == "-colorspace") ++i;
      else { words.clear(); break; }
    }
    if (i >= words.size()) words.clear();
    else words.erase(words.begin(), words.begin() + i);
    found(words);
  }
};

struct Index {
  const repository::AssetSnapshot& snap;
  std::stop_token stop;
  Plan out;
  std::map<std::string, const Json*> by_name;
  std::map<std::string, std::size_t> entries;
  std::set<std::string> selected;

  Index(const repository::AssetSnapshot& snapshot, std::stop_token token) : snap(snapshot), stop(token) {}
  void add(const Json& file, std::string relative, std::string role) {
    check(stop);
    const auto& id = file.at("id").get_ref<const std::string&>();
    const auto it = entries.find(file.at("storage_path").get<std::string>());
    if (it == entries.end()) invalid();
    const auto index = it->second;
    auto size = snap.archive().entries()[index].uncompressed_size;
    if (file.at("size_bytes") != std::to_string(size)) invalid();
    out.files.push_back({role, relative, id, file.at("sha256").get<std::string>(), size, index});
    if (role == "texture") return;
    const auto ext = lower(utf8(path(relative).extension()));
    if (role == "main" && ext != ".obj" && ext != ".mtl") return;
    const bool obj = role == "main" && ext == ".obj";
    References parser{obj, [&](const Words& words) {
      if (words.empty()) { out.warnings.push_back(relative); return; }
      std::string joined;
      for (const auto& word : words) {
        if (!joined.empty()) joined += ' ';
        joined += word;
      }
      const auto dir = relative.substr(0, relative.rfind('/') + 1);
      auto use = [&](const std::string& name) {
        const auto full = dir + name;
        const auto key = unicode::path_collision_key(full);
        auto match = by_name.find(key);
        if (!safe(name) || !safe(full) || dangerous(name) || match == by_name.end() || !match->second ||
            (obj && !lower(name).ends_with(".mtl"))) {
          out.warnings.push_back(full);
          return;
        }
        if (!selected.insert(key).second) return;
        const auto before = out.files.size();
        try { add(*match->second, full, obj ? "mtl" : "texture"); }
        catch (const Error& e) {
          if (e.code != Errc::corrupt_data) throw;
          out.files.resize(before);
          out.warnings.push_back(full);
        }
      };
      if (obj && words.size() > 1) {
        if (!by_name.contains(unicode::path_collision_key(dir + joined))) {
          for (const auto& word : words) use(word);
        } else if (std::any_of(words.begin(), words.end(), [&](const auto& w) {
                     return by_name.contains(unicode::path_collision_key(dir + w));
                   })) out.warnings.push_back(dir + joined);
        else use(joined);
      } else use(joined);
    }};
    verified(snap.archive(), index, file, *out.budget, stop, [&](Bytes b) { parser.feed(b); });
    parser.finish();
  }
};
}  // namespace

Plan plan(const repository::AssetSnapshot& snap, const repository::FileVersion& target, std::stop_token stop) {
  check(stop);
  Index index(snap, stop);
  auto names = take(manifest::original_paths(snap.manifest()));
  const Json* main = nullptr;
  for (const auto& f : snap.manifest().known().at("files")) {
    check(stop);
    const auto& id = f.at("id").get_ref<const std::string&>();
    if (id == target.file_id && f.at("sha256") == target.sha256) main = &f;
    const auto& original = names.at(id);
    auto bind = [&](const std::string& name) {
      auto [it, inserted] = index.by_name.emplace(unicode::path_collision_key(name), &f);
      if (!inserted && it->second != &f) it->second = nullptr;
    };
    bind(original.path);
    for (const auto& name : original.alternatives) bind(name);
  }
  if (!main) throw problem(Errc::conflict, "am.files.version_changed");
  for (const auto& e : snap.archive().entries()) index.entries.emplace(e.raw_name, e.index);
  auto name = names.at(target.file_id).path;
  if (!safe(name)) unsafe();
  index.selected.insert(unicode::path_collision_key(name));
  index.add(*main, name, "main");
  return std::move(index.out);
}

std::string check_references(const paths::OpenedFile& file, std::string_view relative, std::stop_token stop) {
  const auto ext = lower(utf8(path(relative).extension()));
  if (ext != ".obj" && ext != ".mtl") return hash(file, stop);
  References parser{ext == ".obj", [](const Words&) {}};
  auto sum = hash(file, stop, [&](Bytes b) { parser.feed(b); });
  parser.finish();
  return sum;
}

Identity extract(const repository::AssetSnapshot& snap, const Member& member, asset_zip::ReadBudget& budget,
                 const Path& staging, const Path& target, std::stop_token stop, const Hook& point) {
  check(stop);
  if (fs::space(paths::native(staging)).available < member.size)
    throw problem(Errc::insufficient_space, "am.insufficient_space");
  const auto temp = staging / (Uuid::v4().to_string() + ".part");
  auto sink = take(asset_zip::file_sink(temp));
  Identity result;
  try {
    U64 offset = 0;
    std::string head;
    const Json f{{"id", member.id}, {"size_bytes", std::to_string(member.size)}, {"sha256", member.sha}};
    verified(snap.archive(), member.index, f, budget, stop, [&](Bytes b) {
      if (head.size() < 4) head.append(reinterpret_cast<const char*>(b.data()), (std::min)(4 - head.size(), b.size()));
      take(sink->write_at(offset, b));
      offset += b.size();
    });
    take(sink->flush());
    take(sink->close());
    if (member.role != "main" && executable(head)) invalid();
    {
      auto file = take(paths::open_source(temp, false));
      result = file->identity();
      if (result.size != member.size || hash(*file, stop) != member.sha) invalid();
    }
    if (point) point("before_publish");
    check(stop);
    auto published = take(storage::fs::publish_no_replace(temp, target));
    if (!published.durable) throw storage::fs::publish_not_durable_warning(target);
  } catch (...) {
    // The sink owns only a private, newly created staging file.
    (void)sink->discard();
    throw;
  }
  return result;
}
}  // namespace am::application::copies::detail
