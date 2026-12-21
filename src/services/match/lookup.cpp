#include "am/services/match/lookup.hpp"

#include <algorithm>
#include <map>
#include <numeric>
#include <unordered_map>

#include "am/foundation/text_encoding.hpp"
#include "am/foundation/uuid.hpp"
#include "am/services/import/research.hpp"
#include "am/services/match/features.hpp"
#include "am/services/match/image_features.hpp"

namespace am::match {
namespace {
template <class T>
T take(Result<T> value) {
  if (!value) throw value.error();
  return std::move(*value);
}
void take(Result<void> value) {
  if (!value) throw value.error();
}
Error error(Errc code, const char* id) {
  return Error::make(code, "Lookup operation failed").in("services.match").id(id);
}
void cancel(const Options& options) {
  if (options.stop.stop_requested() || (options.cancelled && options.cancelled()))
    throw error(Errc::cancelled, "am.match.cancelled");
}
template <class T, class F>
Result<T> guard(F&& f) {
  try {
    return f();
  } catch (const Error& e) {
    return e;
  } catch (const std::bad_alloc&) {
    return error(Errc::resource_exhausted, "am.db.out_of_memory");
  } catch (...) {
    return error(Errc::io_error, "am.lookup.failed");
  }
}
const std::string eligible = "a.in_trash=0 AND a.health IN ('ok','warn')";
const std::string useful = "f.size<>'0' AND f.origin_kind IN ('imported','user_added')";
std::string basename(std::string_view value) {
  const auto slash = value.find_last_of('/');
  return std::string(value.substr(slash == std::string_view::npos ? 0 : slash + 1));
}
std::string raw_name(const Json& value) {
  if (value.contains("name_raw") && value.value("raw_encoding", std::string{}) == "posix") {
    const auto text = value.at("name_raw").get<std::string>();
    std::string out;
    auto digit = [](char c) { return c <= '9' ? c - '0' : c - 'a' + 10; };
    for (std::size_t i = 0; i + 1 < text.size(); i += 2)
      out += static_cast<char>((digit(text[i]) << 4) | digit(text[i + 1]));
    return out;
  }
  return value.value("name", basename(value.value("path", std::string{})));
}
std::string add(std::string a, std::string_view b) {
  std::string out;
  auto i = a.size(), j = b.size();
  unsigned carry = 0;
  while (i || j || carry) {
    unsigned n = carry;
    if (i) n += static_cast<unsigned>(a[--i] - '0');
    if (j) n += static_cast<unsigned>(b[--j] - '0');
    out += static_cast<char>('0' + n % 10);
    carry = n / 10;
  }
  std::reverse(out.begin(), out.end());
  return out;
}
Json record(const char* type) { return {{"format", "am-lookup-result"}, {"version", 1}, {"type", type}}; }
Json presentation(Json value) {
  for (const auto* key : {"name_raw", "path_raw"})
    if (value.contains(key) && value[key].is_string()) {
      const auto text = value[key].get<std::string>();
      std::vector<std::uint8_t> bytes;
      auto digit = [](char c) { return c <= '9' ? c - '0' : c - 'a' + 10; };
      for (std::size_t i = 0; i + 1 < text.size(); i += 2)
        bytes.push_back(static_cast<std::uint8_t>((digit(text[i]) << 4) | digit(text[i + 1])));
      value[key] = {
          {"base64", text::to_base64(bytes)},
          {"encoding_guess", value.value("raw_encoding", value.value("name_encoding", std::string("unknown")))}};
    }
  value.erase("raw_encoding");
  return value;
}
std::vector<LookupObject> objects(import::SourceInventory facts, const LookupRequest& request) {
  auto& data = facts.value;
  const auto count = request.scan.roots.size();
  std::vector<std::size_t> parent(count);
  std::iota(parent.begin(), parent.end(), 0);
  auto root = [&](std::size_t n) {
    while (parent[n] != n) n = parent[n];
    return n;
  };
  std::vector<bool> directory(count, false);
  for (std::size_t i = 0; i < count; ++i) directory[i] = data["roots"][i].value("_lookup_directory", false);
  std::map<std::string, std::size_t> node_roots;
  for (const auto& n : data["nodes"]) {
    const auto r = n.at("root").get<std::size_t>();
    node_roots[n.at("id").get<std::string>()] = r;
    if (n.at("path") == "" && n.at("kind") == "directory") directory[r] = true;
  }
  // Only an actual archive attempt distinguishes a failed volume set from a naming hint.
  std::set<std::string> attempted;
  for (const auto& a : data["archives"])
    if (a.contains("volume_set")) attempted.insert(a.at("volume_set").get<std::string>());
  std::map<std::string, Json> sets;
  for (const auto& c : data["candidates"])
    for (const auto& s : c["volume_sets"]) {
      const auto key = s.at("id").get<std::string>();
      if (!s.value("confirmed", false) && !attempted.contains(key)) continue;
      sets[key] = s;
      std::optional<std::size_t> head;
      for (const auto& member : s.at("members")) {
        const auto r = node_roots.at(member.get<std::string>());
        if (directory[r]) continue;
        if (!head)
          head = r;
        else {
          const auto a = root(*head), b = root(r);
          parent[std::max(a, b)] = std::min(a, b);
        }
      }
    }
  std::vector<LookupObject> out;
  std::map<std::size_t, std::size_t> by_root;
  for (std::size_t i = 0; i < count; ++i) {
    const auto r = root(i);
    if (!by_root.contains(r)) {
      LookupObject o;
      o.id = "o" + std::to_string(out.size() + 1);
      o.kind = directory[i] ? "directory" : "file";
      by_root[r] = out.size();
      out.push_back(std::move(o));
    }
    out[by_root.at(r)].paths.push_back(presentation(import::describe_source_path(request.scan.roots[i])));
  }
  auto owner = [&](std::size_t r) -> LookupObject& { return out[by_root.at(root(r))]; };
  std::map<std::string, std::size_t> entity_roots;
  std::map<std::string, std::string> entity_paths;
  std::map<std::string, std::size_t> entry_indices;
  auto incomplete = [](LookupObject& o, std::string why) {
    o.complete_set = false;
    o.reasons.insert(std::move(why));
  };
  auto image = [&](LookupObject& o, LookupEntry& file, const Json& image_facts) {
    if (!image_facts.contains("_image")) return;
    file.image = image_facts["_image"];
    const auto status = file.image.value("status", std::string{});
    if (status == "unsupported_build") throw error(Errc::unsupported, "am.features.unsupported_build");
    if (status != "ok") o.reasons.insert("image_" + status);
  };
  // Keep declarations per container even when a directory owns several ready ZIPs.
  std::map<std::string, std::map<std::string, const Json*>> pending;
  auto append = [&](LookupObject& o, LookupEntry file, const Json& source_facts, const char* status) {
    file.id = o.id + "/e" + std::to_string(o.files.size() + 1);
    Json metadata{{"id", file.id}, {"path", file.path}, {"size", file.size}, {"status", status}};
    for (const auto* field : {"path_raw", "name_raw", "raw_encoding"})
      if (source_facts.contains(field)) metadata[field] = source_facts.at(field);
    if (!metadata.contains("raw_encoding") && source_facts.contains("name_encoding"))
      metadata["raw_encoding"] = source_facts.at("name_encoding");
    if (file.probable_exclusion) metadata["probable_exclusion"] = true;
    if (!file.name_usable) metadata["name_ambiguous"] = true;
    o.entries.push_back(presentation(std::move(metadata)));
    o.files.push_back(std::move(file));
  };
  for (const auto& n : data["nodes"]) {
    const auto key = n.at("id").get<std::string>();
    const auto r = n.at("root").get<std::size_t>();
    auto& o = owner(r);
    entity_roots[key] = r;
    const auto path = n.value("path", std::string{});
    entity_paths[key] = path.empty() ? n.value("name", std::string{}) : path;
    if (n.at("kind") != "file") {
      if (n.at("status") == "unavailable")
        incomplete(o, n.value("problem", Json::object()).value("code", std::string("source_unavailable")));
      else if (n.at("kind") == "symlink")
        incomplete(o, "link_not_followed");
      continue;
    }
    LookupEntry f;
    f.name = raw_name(n);
    f.path = entity_paths.at(key);
    f.size = n.value("size", std::string("0"));
    image(o, f, n);
    if (n.contains("_image") && o.kind == "file") o.kind = "image";
    const auto rule = n.value("_exclusion", Json::object());
    f.excluded = rule.value("confidence", std::string{}) == "certain";
    f.probable_exclusion = rule.value("confidence", std::string{}) == "probable";
    const auto kind = n.value("detected", std::string{});
    if (!directory[r] && kind.starts_with("archive.")) o.kind = "archive";
    f.set_member = !kind.starts_with("archive.");
    if (n.contains("sha256")) f.sha256 = n.at("sha256").get<std::string>();
    if (f.excluded)
      ++o.excluded;
    else if (n.at("status") == "unavailable" || n.contains("_limit") || n.contains("_budget_exhausted")) {
      f.set_member = false;
      incomplete(o, n.value("_limit",
                            n.contains("_budget_exhausted")
                                ? std::string("budget_exhausted")
                                : n.value("problem", Json::object()).value("code", std::string("source_unavailable"))));
      f.sha256.reset();
    }
    if (f.probable_exclusion) ++o.probable;
    if (n.contains("_hash_skipped") && !f.excluded) {
      ++o.hash_skipped;
      o.reasons.insert("object_hash_size");
    }
    if (n.contains("_lookup_asset")) {
      f.set_member = false;
      for (const auto& file : n.at("_lookup_asset").at("files"))
        pending[key].emplace(file.at("path").get<std::string>(), &file);
      if (o.kind != "directory") o.asset = n.at("_lookup_asset");
    }
    entry_indices[key] = o.files.size();
    append(o, std::move(f), n,
           n.at("status") == "unavailable"                                                         ? "unavailable"
           : n.value("_exclusion", Json::object()).value("confidence", std::string{}) == "certain" ? "excluded"
                                                                                                   : "available");
  }
  for (const auto& [key, s] : sets) {
    if (s["members"].empty()) continue;
    const auto r = node_roots.at(s["members"][0].get<std::string>());
    entity_roots[key] = r;
    entity_paths[key] = s.value("base", std::string("volume_set"));
    auto& o = owner(r);
    if (o.kind != "directory") o.kind = "volume_set";
    for (const auto& member : s["members"]) {
      auto& member_owner = owner(node_roots.at(member.get<std::string>()));
      if (auto at = entry_indices.find(member.get<std::string>()); at != entry_indices.end())
        member_owner.files[at->second].set_member = false;
    }
  }
  std::map<std::string, Json> summaries;
  for (const auto& a : data["archives"]) {
    const auto key = a.value("node", a.value("volume_set", a.value("entry", std::string{})));
    summaries[key] = a;
  }
  for (const auto& e : data["archive_entries"]) {
    const auto container = e.at("archive").get<std::string>();
    if (!entity_roots.contains(container)) continue;
    const auto r = entity_roots.at(container);
    auto& o = owner(r);
    const auto key = e.at("id").get<std::string>();
    entity_roots[key] = r;
    entity_paths[key] = entity_paths[container] + "!/" + e.value("path", std::string{});
    if (e.at("kind") != "file" || (e.value("_lookup_ignored", false) && !e.contains("_image"))) continue;
    LookupEntry f;
    f.path = entity_paths.at(key);
    f.name = basename(e.value("path", std::string{}));
    f.size = e.at("size").get<std::string>();
    image(o, f, e);
    if (auto archive = pending.find(container); archive != pending.end()) {
      auto declared = archive->second.extract(e.at("path").get<std::string>());
      if (!declared.empty()) {
        const auto& expected = *declared.mapped();
        if (expected.at("size") != f.size) incomplete(o, "asset_file_size_mismatch");
        if (request.mode == "deep") {
          if (!e.contains("sha256"))
            incomplete(o, "file_hash_unavailable");
          else if (expected.at("sha256") != e.at("sha256"))
            incomplete(o, "asset_file_hash_mismatch");
        }
      }
    }
    f.visual_only = e.value("_lookup_ignored", false);
    f.name_usable = !e.value("_legacy_ambiguous", false);
    f.excluded = e.value("_lookup_excluded", false);
    f.probable_exclusion = e.value("_probable_exclusion", false);
    f.set_member = !e.value("_lookup_expanded", false);
    if (e.contains("sha256")) f.sha256 = e["sha256"].get<std::string>();
    if (e.contains("crc32") && e.at("status") == "available" && !e.contains("problem"))
      f.crc32 = e["crc32"].get<std::string>();
    if (f.excluded)
      ++o.excluded;
    else if (e.at("status") != "available" || e.contains("problem")) {
      incomplete(o, e.value("problem", Json::object()).value("code", std::string("entry_unavailable")));
      f.sha256.reset();
      f.crc32.reset();
      f.set_member = false;
    }
    if (f.probable_exclusion) ++o.probable;
    if (!f.name_usable) ++o.legacy;
    append(o, std::move(f), e,
           e.value("_lookup_excluded", false) ? "excluded"
           : e.at("status") == "available"    ? "available"
                                              : "unavailable");
  }
  for (const auto& [key, a] : summaries)
    if (entity_roots.contains(key)) {
      auto& o = owner(entity_roots.at(key));
      if (a.at("status") != "listed" || a.value("_partial", false)) {
        const auto p = a.value("problem", Json::object());
        incomplete(o, p.value("limit", p.value("code", a.value("_partial_reason", std::string("archive_incomplete")))));
      }
    }
  for (const auto& [key, missing] : pending)
    if (!missing.empty()) incomplete(owner(entity_roots.at(key)), "asset_file_missing");
  for (std::size_t i = 0; i < count; ++i)
    if (data["roots"][i].value("_lookup_truncated", false)) incomplete(owner(i), "max_entries");
  if (request.mode == "deep")
    for (auto& o : out)
      for (const auto& f : o.files)
        if (!f.excluded && f.set_member && f.size != "0" && !f.sha256) incomplete(o, "file_hash_unavailable");
  return out;
}

Result<Json> find_object(sqlite3* raw, VisualQueries& queries, const LookupObject& object, const Options& options,
                         bool deep, const Sink& sink, const ObjectEvidenceSink& references) {
  return guard<Json>([&] {
    take(validate(options));
    cancel(options);
    if (!raw) throw error(Errc::incomplete, "am.match.index_rebuild_required");
    auto db = db::Connection::borrow(raw);
    std::map<std::string, std::vector<const LookupEntry*>> hashes, names;
    std::set<std::string> set_hashes, crc;
    for (const auto& f : object.files)
      if (!f.excluded && !f.visual_only && f.size != "0") {
        if (f.sha256) {
          hashes[*f.sha256].push_back(&f);
          if (f.set_member) set_hashes.insert(*f.sha256);
        }
        if (f.name_usable) names[name_key(f.name) + '\0' + f.size].push_back(&f);
        if (f.crc32) crc.insert(*f.crc32 + '\0' + f.size);
      }
    std::map<std::string, std::set<std::string>> banned;
    std::set<std::string> candidates;
    auto query = [&](std::string sql, const std::vector<std::string>& params) {
      auto q = take(db.prepare(sql));
      int index = 0;
      for (const auto& p : params) {
        ++index;
        if (params.size() == 3 && index == 2)
          take(q.bind(index, static_cast<std::int64_t>(std::stoll(p))));
        else
          take(q.bind(index, p));
      }
      std::vector<std::string> rows;
      while (take(q.step()) == db::Step::row) {
        cancel(options);
        rows.push_back(take(q.text(0)));
        if (rows.size() > options.max_file_fanout) break;
      }
      return rows;
    };
    auto select = [&](const std::string& method, const std::string& key, std::string sql,
                      std::vector<std::string> params) {
      auto rows = query(std::move(sql), params);
      if (rows.size() > options.max_file_fanout)
        banned[method].insert(key);
      else
        candidates.insert(rows.begin(), rows.end());
    };
    for (const auto& [hash, unused] : hashes) {
      (void)unused;
      select("sha256_file", hash,
             "SELECT DISTINCT f.asset_id FROM files f JOIN assets a USING(asset_id) WHERE f.sha256=? AND " + useful +
                 " AND " + eligible,
             {hash});
      select("sha256_input", hash,
             "SELECT DISTINCT f.asset_id FROM input_objects f JOIN assets a USING(asset_id) WHERE f.sha256=? AND "
             "f.size<>'0' AND " +
                 eligible,
             {hash});
    }
    for (const auto& [key, unused] : names) {
      (void)unused;
      const auto at = key.find('\0');
      const auto name = key.substr(0, at), size = key.substr(at + 1);
      select("name_size", key,
             "SELECT f.asset_id FROM files f JOIN assets a USING(asset_id) WHERE f.name_key=?1 AND length(f.size)=?2 "
             "AND f.size=?3 AND " +
                 useful + " AND " + eligible +
                 " UNION SELECT f.asset_id FROM input_objects f JOIN assets a USING(asset_id) WHERE f.name_key=?1 AND "
                 "length(f.size)=?2 AND f.size=?3 AND f.size<>'0' AND " +
                 eligible,
             {name, std::to_string(size.size()), size});
    }
    if (options.include_weak)
      for (const auto& key : crc) {
        const auto at = key.find('\0');
        const auto size = key.substr(at + 1);
        select("crc32_size", key,
               "SELECT DISTINCT f.asset_id FROM input_entries f JOIN assets a USING(asset_id) WHERE f.crc32=?1 AND "
               "length(f.size)=?2 AND f.size=?3 AND f.size<>'0' AND f.entry_kind='file' AND f.result IN "
               "('included','included_renamed') AND " +
                   eligible,
               {key.substr(0, at), std::to_string(size.size()), size});
      }
    const bool sets = deep && object.complete_set && !set_hashes.empty();
    if (sets) {
      auto features = take(set_features(std::vector<std::string>(set_hashes.begin(), set_hashes.end())));
      auto q = take(db.prepare("SELECT asset_id FROM assets a WHERE set_sha256=? AND " + eligible));
      take(q.bind(1, *features.sha256));
      while (take(q.step()) == db::Step::row) {
        cancel(options);
        candidates.insert(take(q.text(0)));
      }
      for (std::size_t i = 0; i < features.buckets.size(); ++i) {
        auto b =
            take(db.prepare("SELECT x.asset_id FROM asset_lsh x JOIN assets a ON a.asset_id=x.asset_id WHERE x.band=? "
                            "AND x.bucket=? AND " +
                            eligible));
        take(b.bind(1, static_cast<std::int64_t>(i)));
        take(b.bind(2, features.buckets[i]));
        while (take(b.step()) == db::Step::row) {
          cancel(options);
          candidates.insert(take(b.text(0)));
        }
      }
    }
    std::map<std::string, Json> visual;
    if (deep) {
      std::vector<std::pair<std::string, std::uint64_t>> images;
      for (const auto& f : object.files)
        if (!f.excluded && f.image.value("status", std::string{}) == "ok")
          images.emplace_back(f.id, f.image.at("phash").get<std::uint64_t>());
      if (!images.empty()) visual = take(queries.matches(images, options, {}, true));
      for (const auto& [asset, unused] : visual) {
        (void)unused;
        candidates.insert(asset);
      }
    }
    if (object.asset) candidates.insert(object.asset->at("asset").get<std::string>());
    std::uint64_t matches = 0, exact_matches = 0;
    for (const auto& asset : candidates) {
      cancel(options);
      auto a = take(db.prepare("SELECT revision,manifest_sha256 FROM assets a WHERE asset_id=? AND " + eligible));
      take(a.bind(1, asset));
      if (take(a.step()) != db::Step::row) continue;
      const auto revision = a.integer(0);
      const auto manifest = take(a.text(1));
      std::map<std::string, Json> evidence;
      if (visual.contains(asset)) evidence["image_phash"] = visual.at(asset);
      auto add_evidence = [&](const std::string& method, const std::string& kind, bool exact) -> Json& {
        auto& e = evidence[method];
        if (e.is_null()) e = {{"method", method}, {"kind", kind}, {"exact", exact}, {"details", Json::object()}};
        return e;
      };
      std::set<std::string> other, shared, file_keys, name_keys, input_keys;
      std::map<std::string, std::string> sizes;
      auto f = take(db.prepare("SELECT file_id,name,size,sha256 FROM files f WHERE asset_id=? AND " + useful +
                               " ORDER BY sha256,file_id"));
      take(f.bind(1, asset));
      while (take(f.step()) == db::Step::row) {
        cancel(options);
        const auto ref = take(f.text(0)), name = take(f.text(1)), size = take(f.text(2)), hash = take(f.text(3));
        other.insert(hash);
        sizes[hash] = size;
        if (auto found = hashes.find(hash); found != hashes.end() && !banned["sha256_file"].contains(hash)) {
          auto& d = add_evidence("sha256_file", "same_file", true)["details"];
          if (d.empty()) d = {{"shared_files", 0}, {"shared_bytes", "0"}, {"file_pairs", 0}, {"files", Json::array()}};
          if (file_keys.insert(hash).second) {
            d["shared_files"] = file_keys.size();
            d["shared_bytes"] = add(d["shared_bytes"].get<std::string>(), size);
          }
          const auto& copies = found->second;
          const auto old = d["file_pairs"].get<std::uint64_t>();
          if (copies.size() > UINT64_MAX - old) throw error(Errc::resource_exhausted, "am.match.count_overflow");
          d["file_pairs"] = old + copies.size();
          auto& files = d["files"];
          // Import needs every reference. Lookup only needs the remaining examples.
          const auto count = references ? copies.size() : std::min(copies.size(), 20 - files.size());
          for (std::size_t i = 0; i < count; ++i) {
            const auto* entry = copies[i];
            if (files.size() < 20) files.push_back({{"source_ref", entry->id}, {"file_ref", ref}});
            if (references) take(references(asset, {{"method", "sha256_file"}, {"kind", "same_file"},
              {"exact", true}, {"node", entry->id}, {"object_id", ref}}));
          }
        }
        const auto key = name_key(name) + '\0' + size;
        if (names.contains(key) && !banned["name_size"].contains(key)) {
          name_keys.insert(key);
          if (references) for (const auto* entry : names.at(key))
            take(references(asset, {{"method", "name_size"}, {"kind", "name_size"}, {"exact", false},
              {"node", entry->id}, {"object_id", ref}}));
        }
      }
      bool asset_input = false;
      auto inputs =
          take(db.prepare("SELECT name_key,size,sha256,kind,object_id FROM input_objects WHERE asset_id=? AND size<>'0' ORDER BY "
                          "object_id,volume_index"));
      take(inputs.bind(1, asset));
      while (take(inputs.step()) == db::Step::row) {
        cancel(options);
        const auto key = take(inputs.text(0)) + '\0' + take(inputs.text(1));
        if (names.contains(key) && !banned["name_size"].contains(key)) {
          name_keys.insert(key);
          if (references) for (const auto* entry : names.at(key))
            take(references(asset, {{"method", "name_size"}, {"kind", "name_size"}, {"exact", false},
              {"node", entry->id}, {"object_id", take(inputs.text(4))}}));
        }
        if (!inputs.is_null(2)) {
          const auto hash = take(inputs.text(2));
          if (hashes.contains(hash) && !banned["sha256_input"].contains(hash)) {
            input_keys.insert(hash);
            if (references) for (const auto* entry : hashes.at(hash))
              take(references(asset, {{"method", "sha256_input"}, {"kind", "same_input"}, {"exact", true},
                {"node", entry->id}, {"object_id", take(inputs.text(4))}}));
            const auto kind = take(inputs.text(3));
            asset_input = asset_input || kind == "archive" || kind == "multivolume_archive";
          }
        }
      }
      if (!input_keys.empty())
        add_evidence("sha256_input", "same_input", true)["details"] = {{"matched_keys", input_keys.size()}};
      if (!name_keys.empty())
        add_evidence("name_size", "name_size", false)["details"] = {{"matched_keys", name_keys.size()}};
      if (options.include_weak && !crc.empty()) {
        auto entries =
            take(db.prepare("SELECT DISTINCT crc32,size FROM input_entries WHERE asset_id=? AND size<>'0' AND crc32 IS "
                            "NOT NULL AND entry_kind='file' AND result IN ('included','included_renamed')"));
        take(entries.bind(1, asset));
        std::uint64_t matched = 0;
        while (take(entries.step()) == db::Step::row) {
          cancel(options);
          const auto key = take(entries.text(0)) + '\0' + take(entries.text(1));
          if (crc.contains(key) && !banned["crc32_size"].contains(key)) ++matched;
        }
        if (matched) {
          auto& e = add_evidence("crc32_size", "crc32_size", false);
          e["score"] = static_cast<double>(matched) / static_cast<double>(crc.size());
          e["details"] = {{"matched", matched}, {"total", crc.size()}};
        }
      }
      if (sets && !other.empty()) {
        std::set_intersection(set_hashes.begin(), set_hashes.end(), other.begin(), other.end(),
                              std::inserter(shared, shared.end()));
        const auto total = set_hashes.size() + other.size() - shared.size();
        const auto score = static_cast<double>(shared.size()) / static_cast<double>(total);
        if (score >= options.min_jaccard) {
          const bool equal = shared.size() == set_hashes.size() && shared.size() == other.size();
          auto& e = add_evidence(equal ? "set_equal" : "set_overlap",
                                 equal                           ? "set_equal"
                                 : score >= options.near_jaccard ? "set_near"
                                                                 : "set_overlap",
                                 true);
          e["score"] = score;
          std::string bytes = "0";
          for (const auto& hash : shared) bytes = add(std::move(bytes), sizes.at(hash));
          e["details"] = {{"intersection", shared.size()}, {"union", total}, {"shared_bytes", bytes}};
        }
      }
      if (object.asset && object.asset->at("asset") == asset) {
        const auto rev = object.asset->at("rev").get<std::int64_t>();
        const auto kind = rev > revision                                    ? "newer"
                          : rev < revision                                  ? "older"
                          : object.asset->at("manifest_sha256") == manifest ? "same_revision_same_content"
                                                                            : "same_revision_different_content";
        add_evidence("same_asset_id", kind, true);
      }
      if (evidence.empty()) continue;
      auto row = record("match");
      row["object"] = object.id;
      row["asset"] = {{"asset", asset}, {"rev", revision}};
      row["level"] = "file";
      row["evidence"] = Json::array();
      bool exact = false;
      for (auto& [method, e] : evidence) {
        exact = exact || e["exact"].get<bool>();
        if (method == "set_equal" || method == "set_overlap" || method == "same_asset_id" ||
            (method == "sha256_input" && asset_input))
          row["level"] = "asset";
        row["evidence"].push_back(std::move(e));
      }
      take(sink(row));
      ++matches;
      if (exact) ++exact_matches;
    }
    Json fanout = Json::object();
    for (const auto* method : {"sha256_input", "sha256_file", "name_size", "crc32_size"})
      fanout[method] = banned[method].size();
    return Json{{"matches", matches}, {"exact_matches", exact_matches}, {"fanout_skipped", fanout}};
  });
}

}  // namespace

Result<Json> Service::find_for_object(const LookupObject& object, const Options& options, bool deep,
                                      const Sink& sink, const ObjectEvidenceSink& references) const {
  return guard<Json>([&] {
    VisualQueries queries(database_);
    return take(find_object(database_, queries, object, options, deep, sink, references));
  });
}

Result<std::vector<LookupObject>> prepare_lookup(const LookupRequest& request) {
  return guard<std::vector<LookupObject>>([&] {
    take(validate(request.matching));
    cancel(request.matching);
    if (request.mode != "fast" && request.mode != "deep")
      throw error(Errc::invalid_argument, "am.lookup.options_invalid");
    auto scan = request.scan;
    scan.library.reset();
    scan.skip_identical = false;
    scan.hash_inputs = true;
    scan.stop = request.matching.stop;
    scan.research = std::make_shared<import::ResearchScan>();
    scan.research->lookup = true;
    if (request.mode == "deep")
      scan.research->image_stream = [limits = request.image_limits] {
        auto stream = std::make_shared<image::Stream>(limits);
        return import::ResearchScan::ImageStream{
            [stream](std::span<const std::byte> bytes) { return stream->write(bytes); },
            [stream]() -> Result<import::PlanJson> {
              auto result = stream->finish();
              if (!result) {
                if (result.error().message_id == "am.features.unsupported_build")
                  return import::PlanJson{{"status", "unsupported_build"}};
                return result.error();
              }
              return import::PlanJson(image_value(*result));
            }};
      };
    scan.research->level = request.mode == "deep" ? import::ResearchLevel::deep : import::ResearchLevel::structure;
    if (request.mode == "fast") scan.research->max_object_hash_bytes = request.max_object_hash_bytes;
    const auto parent = request.work ? *request.work : std::filesystem::temp_directory_path();
    const auto temporary = parent / ("am-lookup-" + Uuid::v4().to_string());
    scan.research->temporary = temporary;
    struct Temporary {
      std::filesystem::path path;
      ~Temporary() {
        std::error_code ignored;
        std::filesystem::remove_all(path, ignored);
      }
    } cleanup{temporary};
    return objects(take(import::scan_sources(scan)), request);
  });
}
Result<Json> match_lookup(sqlite3* index, const LookupRequest& request, std::vector<LookupObject> input,
                          const Sink& sink) {
  return guard<Json>([&] {
    std::uint64_t total = 0, exact = 0, heuristic = 0, incomplete = 0, skipped = 0;
    Json fanout{{"sha256_input", 0}, {"sha256_file", 0}, {"name_size", 0}, {"crc32_size", 0}};
    VisualQueries queries(index);
    for (auto& o : input) {
      cancel(request.matching);
      if (request.matching.images_without_features &&
          std::any_of(o.files.begin(), o.files.end(), [](const auto& f) { return !f.image.empty(); }))
        o.reasons.insert("images_without_features");
      auto object = record("object");
      object["id"] = o.id;
      object["kind"] = o.kind;
      object["paths"] = o.paths;
      object["entries"] = std::move(o.entries);
      take(sink(object));
      auto result = take(find_object(index, queries, o, request.matching, request.mode == "deep", sink, {}));
      auto summary = record("object_summary");
      summary["object"] = o.id;
      summary["matches"] = result["matches"];
      const auto found = result["exact_matches"].get<std::uint64_t>() > 0 ? "found_exact"
                         : result["matches"].get<std::uint64_t>() > 0     ? "found_heuristic_only"
                                                                          : "not_found";
      summary["result"] = found;
      summary["completeness"] = (o.reasons.empty() ? "complete" : "incomplete");
      summary["reasons"] = o.reasons;
      summary["excluded_entries"] = o.excluded;
      summary["probable_exclusions"] = o.probable;
      summary["ambiguous_names"] = o.legacy;
      summary["fanout_skipped"] = result["fanout_skipped"];
      if (o.hash_skipped) summary["hash_skipped"] = "size";
      take(sink(summary));
      ++total;
      exact += std::string_view(found) == "found_exact";
      heuristic += std::string_view(found) == "found_heuristic_only";
      incomplete += !o.reasons.empty();
      skipped += o.hash_skipped;
      for (auto it = fanout.begin(); it != fanout.end(); ++it)
        it.value() = it.value().get<std::uint64_t>() + result["fanout_skipped"][it.key()].get<std::uint64_t>();
    }
    auto summary = record("summary");
    summary["objects"] = total;
    summary["found_exact"] = exact;
    summary["found_heuristic_only"] = heuristic;
    summary["not_found"] = total - exact - heuristic;
    summary["fanout_skipped"] = fanout;
    summary["params"] = {{"mode", request.mode},
                         {"min_jaccard", request.matching.min_jaccard},
                         {"near_jaccard", request.matching.near_jaccard},
                         {"max_file_fanout", request.matching.max_file_fanout},
                         {"include_weak", request.matching.include_weak},
                         {"max_object_hash_bytes", std::to_string(request.max_object_hash_bytes)}};
    summary["completeness"] = {{"status", incomplete ? "incomplete" : "complete"},
                               {"incomplete_objects", incomplete},
                               {"hash_skipped", skipped}};
    if (request.mode == "deep") {
      summary["params"]["image"] = {{"identical_max", request.matching.identical_max},
                                    {"similar_max", request.matching.similar_max}};
      summary["completeness"]["images_without_features"] = request.matching.images_without_features;
    }
    cancel(request.matching);
    take(sink(summary));
    return summary;
  });
}
}  // namespace am::match
