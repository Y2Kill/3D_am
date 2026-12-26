#include "am/services/import/draft.hpp"

#include <algorithm>
#include <array>
#include <map>
#include <set>

#include "am/foundation/text_encoding.hpp"
#include "am/foundation/unicode.hpp"
#include "active_archives.hpp"
#include "detail.hpp"
#include "draft_scan.hpp"
#include "matching.hpp"

namespace am::import {
namespace {
using namespace detail;
using J = PlanJson;

template <class T, class F>
Result<T> guarded(F&& fn) {
  try {
    return fn();
  } catch (const Error& e) {
    return e;
  } catch (const std::bad_alloc&) {
    return error("am.import.out_of_memory", {}, Errc::resource_exhausted);
  } catch (...) {
    return error("am.import.plan_invalid");
  }
}
std::string entry_id(const J& e) {
  return e.at(e.contains("node") ? "node" : "archive_entry").get<std::string>();
}
std::string archive_key(const J& a) {
  return a.at(a.contains("node") ? "node" : a.contains("entry") ? "entry" : "volume_set").get<std::string>();
}
bool contains(const J& list, const J& item) {
  return std::find(list.begin(), list.end(), item) != list.end();
}
void add(J& list, const J& item) {
  if (!contains(list, item)) list.push_back(item);
}
J& candidate(J& candidates, std::string_view id) {
  for (auto& c : candidates)
    if (c.at("id").get_ref<const std::string&>() == id) return c;
  throw error("am.import.draft.candidate", std::string(id));
}
struct Decision {
  bool renamed = false, confirmed = false;
  std::optional<DraftAction> action;
};
struct Edits {
  std::map<std::string, Decision, std::less<>> decisions;
  std::set<std::string> entries;
  std::size_t serial = 0;
  bool stale = false;
  std::optional<MatchStamp> stamp;
};
struct Snapshot {
  J candidates, archives, matching;
  std::vector<BoundaryDetail> boundaries;
  Edits edits;
};
struct Group {
  std::vector<std::size_t> members;
};
}  // namespace

struct ImportDraft::Impl {
  SourceInventory data;
  ScanRequest matching;
  DraftScan scan;
  std::string source_kind;
  Edits edits;
  std::unique_ptr<Snapshot> previous;
  std::map<std::string, std::size_t, std::less<>> nodes, archives, records;
  std::map<std::string, std::string> top;
  std::map<std::string, std::vector<std::size_t>> listings;
  std::set<std::string> ready;
  // Entries outside the initial plan still have their scan-time exclusions and URL suggestions.
  std::map<std::string, J> detached;
  std::multimap<std::string, J> links;

  const J& node(std::size_t i) const { return data.value.at("nodes").at(i); }
  std::string id(std::size_t i) const { return node(i).at("id"); }
  void index() {
    for (const auto& n : data.value.at("nodes")) nodes.emplace(n.at("id"), nodes.size());
    for (const auto& e : data.value.at("archive_entries")) records.emplace(e.at("id"), records.size());
    for (const auto& a : data.value.at("archives")) {
      const auto key = archive_key(a);
      archives.emplace(key, archives.size());
      if (a.contains("entry")) {
        const auto& e = data.value.at("archive_entries").at(records.at(key));
        top[key] = top.at(e.at("archive"));
      } else if (a.contains("volume_set")) {
        top[key] = a.at("volumes").at(0).at("node");
      } else top[key] = key;
      listings[top.at(key)].push_back(archives.at(key));
    }
    auto remember = [&](const J& c) {
      for (const auto* key : {"suggested_links", "filtered_links"})
        for (const auto& link : c.at(key)) links.emplace(link.at("node"), link);
      for (const auto& e : c.at("entries")) {
        if (!e.contains("node")) continue;
        const auto key = entry_id(e);
        if (c.at("kind") == "ready_asset") ready.insert(key);
        // A plain include can be reconstructed without retaining a duplicate JSON tree.
        if (e.size() != 2 || e.at("decision") != "include") detached.emplace(key, e);
      }
    };
    for (const auto& c : data.value.at("candidates")) remember(c);
    for (const auto& c : scan.outside) remember(c);
    scan.outside.clear();
  }

  // Build the next state off to the side. Publication and undo only swap owned
  // containers; nodes, hashes and archive records never enter the undo buffer.
  void exchange(Snapshot& s) noexcept {
    data.value["candidates"].swap(s.candidates);
    data.value["archives"].swap(s.archives);
    data.value["scan"]["matching"].swap(s.matching);
    data.boundaries.swap(s.boundaries);
    std::swap(edits, s.edits);
  }
  template <class F>
  void edit(F&& fn) {
    auto next = std::make_unique<Snapshot>();
    next->candidates = data.value.at("candidates");
    next->archives = data.value.at("archives");
    next->matching = data.value.at("scan").at("matching");
    next->boundaries = data.boundaries;
    next->edits = edits;
    fn(*next);
    exchange(*next);
    previous = std::move(next);
  }

  bool needs_confirmation(const J& c, const Decision& d) const {
    return data.payload_dir.value_or(false) && c.at("confidence") == "low" && !d.confirmed;
  }
  std::vector<std::size_t> candidate_archives(const J& c) const {
    std::vector<std::size_t> result;
    for (const auto& e : c.at("entries")) {
      if (!e.contains("node")) continue;
      const auto it = listings.find(e.at("node"));
      if (it != listings.end()) result.insert(result.end(), it->second.begin(), it->second.end());
    }
    return result;
  }
  void resolve(Snapshot& s, J& c) const {
    const auto user = s.edits.decisions.find(c.at("id").get_ref<const std::string&>());
    const auto choice = user == s.edits.decisions.end() ? Decision{} : user->second;
    if (choice.action == DraftAction::skip) {
      c["action"] = "skip";
      return;
    }
    bool ask = needs_confirmation(c, choice) || (!choice.action && !c.at("matches").empty());
    std::map<std::string, std::string> decisions;
    for (const auto& e : c.at("entries")) {
      decisions.emplace(entry_id(e), e.at("decision"));
      if (e.contains("node") && e.at("decision") == "ask") ask = true;
    }
    for (const auto& v : c.at("volume_sets")) {
      const auto& head = v.at("members").at(0);
      if (decisions.at(head) == "include" && v.at("confirmed") == false) ask = true;
    }
    // Only expanded descendants can keep a candidate waiting.
    std::set<std::string> active;
    for (auto index : candidate_archives(c)) {
      const auto& a = s.archives.at(index);
      const auto key = archive_key(a);
      if (a.contains("entry")) {
        const auto& e = data.value.at("archive_entries").at(records.at(key));
        if (!active.contains(e.at("archive")) || decisions.at(key) != "expand") continue;
      } else {
        const auto it = decisions.find(top.at(key));
        if (it == decisions.end() || it->second != "include") continue;
      }
      active.insert(key);
      if (a.at("status") != "listed" ||
          (a.contains("name_encoding") && a.at("name_encoding").at("decision") == "ask")) ask = true;
    }
    for (const auto& e : c.at("entries"))
      if (e.contains("archive_entry") && e.at("decision") == "ask" &&
          active.contains(data.value.at("archive_entries").at(records.at(entry_id(e))).at("archive"))) ask = true;
    if (!choice.action && (contains(c.at("reasons"), "ready_asset_invalid") ||
                           contains(c.at("reasons"), "has_unavailable"))) ask = true;
    c["action"] = ask ? "ask" : "import";
  }

  // No action means boundary confirmation. Resolve each selected candidate
  // once, against the same unpublished snapshot, even for a large selection.
  template <class Ids>
  Result<void> decide(const Ids& ids, std::optional<DraftAction> action) {
    return guarded<void>([&]() -> Result<void> {
      if (ids.empty()) return error("am.import.draft.candidate");
      std::set<std::string_view> pending(ids.begin(), ids.end());
      edit([&](Snapshot& s) {
        for (auto& c : s.candidates) {
          const auto& key = c.at("id").get_ref<const std::string&>();
          if (!pending.erase(key)) continue;
          auto& choice = s.edits.decisions[key];
          if (action == DraftAction::import && needs_confirmation(c, choice))
            throw error("am.import.draft.confirm", key);
          if (action) choice.action = action;
          else choice.confirmed = true;
          resolve(s, c);
          if (pending.empty()) return;
        }
        throw error("am.import.draft.candidate", std::string(*pending.begin()));
      });
      return {};
    });
  }

  BoundaryChange regroup(Snapshot&, BoundaryEdit, std::span<const std::string>) const;

  // Project user choices into the private matching copy. Keep the original
  // listing and inactive decisions intact for a later re-expansion or undo.
  void project_entries(SourceInventory& working) const {
    auto& value = working.value;
    if (value.at("archive_entries").empty()) return;
    value["version"] = 6;
    const auto view = take(source_view(working));
    for (std::size_t i = 0; i < view.archive_entries().size(); ++i)
      value.at("archive_entries")[i]["path"] = view.archive_entries()[i].path;
    for (std::size_t i = 0; i < view.candidates().size(); ++i) {
      const auto& c = view.candidates()[i];
      if (c.archive_decisions.empty()) continue;
      const auto active = active_archives(view, c);
      for (auto& e : value.at("candidates")[i].at("entries")) {
        if (!e.contains("archive_entry")) continue;
        const auto index = records.at(entry_id(e));
        if (!active.contains(view.archive_entries().at(index).archive) ||
            archive_entry_decision(view, c, index).decision == EntryDecision::exclude)
          e["decision"] = "exclude";
      }
    }
  }
};

ImportDraft::ImportDraft(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
ImportDraft::ImportDraft(ImportDraft&&) noexcept = default;
ImportDraft& ImportDraft::operator=(ImportDraft&&) noexcept = default;
ImportDraft::~ImportDraft() = default;

Result<ImportDraft> ImportDraft::create(const ScanRequest& request) {
  return guarded<ImportDraft>([&] {
    if (request.research) throw error("am.import.arguments_invalid");
    auto impl = std::make_unique<Impl>();
    impl->data = take(detail::inventory(request, &impl->scan));
    MatchStamp stamp;
    take(match_candidates(impl->data, request, &stamp));
    if (request.library) {
      impl->edits.stamp = std::move(stamp);
      auto& m = impl->matching;
      m.library = std::filesystem::absolute(*request.library);
      m.profile = request.profile;
      m.matching = request.matching;
      m.matching.cancelled = {};
      m.matching.progress = {};
      m.matching.verdict = {};
      m.min_crc_overlap = request.min_crc_overlap;
      m.near_crc_overlap = request.near_crc_overlap;
      m.skip_identical = request.skip_identical;
    }
    impl->source_kind = request.profile.settings.value("provenance", J::object()).value("parent_as", "");
    impl->index();
    return ImportDraft(std::move(impl));
  });
}
std::span<const std::size_t> ImportDraft::parents() const noexcept { return impl_->scan.parents; }
const SourceInventory& ImportDraft::inventory() const noexcept { return impl_->data; }
Result<ImportPlan> ImportDraft::plan() const {
  return guarded<ImportPlan>([&] {
    auto plan = finish_plan(impl_->data.value);
    take(validate_plan(plan));
    return plan;
  });
}
Result<void> ImportDraft::undo() {
  if (!impl_->previous) return error("am.import.draft.undo");
  impl_->exchange(*impl_->previous);
  impl_->previous.reset();
  return {};
}

Result<void> ImportDraft::rename(std::string_view id, std::string_view title) {
  return guarded<void>([&]() -> Result<void> {
    if (!text::is_valid_utf8(title) || title.find_first_not_of(" \t\r\n") == std::string_view::npos ||
        title.find('\0') != std::string_view::npos) return error("am.import.draft.title");
    impl_->edit([&](Snapshot& s) {
      auto& c = candidate(s.candidates, id);
      if (c.at("kind") == "ready_asset") throw error("am.import.draft.title");
      c["title_hint"] = title;
      s.edits.decisions[std::string(id)].renamed = true;
    });
    return {};
  });
}
Result<void> ImportDraft::set_action(std::span<const std::string> ids, DraftAction action) {
  return impl_->decide(ids, action);
}
Result<void> ImportDraft::confirm_boundary(std::span<const std::string> ids) {
  return impl_->decide(ids, std::nullopt);
}
Result<void> ImportDraft::set_action(std::string_view id, DraftAction action) {
  return impl_->decide(std::array{id}, action);
}
Result<void> ImportDraft::confirm_boundary(std::string_view id) {
  return impl_->decide(std::array{id}, std::nullopt);
}
Result<void> ImportDraft::set_entry(std::string_view id, std::string_view entry, EntryEdit op) {
  return guarded<void>([&]() -> Result<void> {
    impl_->edit([&](Snapshot& s) {
      auto& c = candidate(s.candidates, id);
      const auto invalid = error("am.import.draft.entry", std::string(entry));
      if (c.at("kind") == "ready_asset") throw invalid;
      auto& entries = c.at("entries");
      auto found = std::find_if(entries.begin(), entries.end(), [&](const auto& e) { return entry_id(e) == entry; });
      if (found == entries.end() || found->at("decision") == "skip") throw invalid;
      if (op == EntryEdit::expand) {
        auto a = impl_->archives.find(entry);
        if (!found->contains("archive_entry") || a == impl_->archives.end() ||
            s.archives.at(a->second).at("status") != "listed") throw invalid;
      }
      const auto decision = op == EntryEdit::expand ? "expand" : op == EntryEdit::exclude ? "exclude" : "include";
      auto apply = [&](J& e) {
        e["decision"] = decision;
        for (const auto* key : {"rule_id", "confidence", "explanation_id"}) e.erase(key);
        s.edits.entries.insert(entry_id(e));
      };
      apply(*found);
      s.edits.stale = true;
      for (const auto& v : c.at("volume_sets"))
        if (contains(v.at("members"), entry))
          for (auto& e : entries)
            if (e.contains("node") && contains(v.at("members"), e.at("node"))) apply(e);
      impl_->resolve(s, c);
    });
    return {};
  });
}

Result<PlanJson> ImportDraft::encoding_options(std::string_view key) const {
  return guarded<J>([&] {
    const auto it = impl_->archives.find(key);
    if (it != impl_->archives.end()) {
      const auto& a = impl_->data.value.at("archives").at(it->second);
      if (a.contains("name_encoding")) return a.at("name_encoding").at("alternatives");
    }
    throw error("am.import.draft.encoding", std::string(key));
  });
}
Result<void> ImportDraft::choose_encoding(std::string_view key, std::string_view encoding) {
  return guarded<void>([&]() -> Result<void> {
    const auto options = take(encoding_options(key));
    if (std::none_of(options.begin(), options.end(), [&](const auto& o) { return o.at("encoding").template get_ref<const std::string&>() == encoding; }))
      return error("am.import.draft.encoding", std::string(key));
    impl_->edit([&](Snapshot& s) {
      auto& enc = s.archives.at(impl_->archives.find(key)->second).at("name_encoding");
      s.edits.stale = true;
      enc["basis"] = "user";
      enc["chosen"] = encoding;
      enc["exact"] = false;
      enc["decision"] = "auto";
      const auto& owner = impl_->top.at(std::string(key));
      for (auto& c : s.candidates)
        for (const auto& e : c.at("entries"))
          if (e.contains("node") && e.at("node") == owner) {
            impl_->resolve(s, c);
            return;
          }
      throw error("am.import.draft.encoding", std::string(key));
    });
    return {};
  });
}
Result<BoundaryChange> ImportDraft::change_boundaries(BoundaryEdit op, std::span<const std::string> ids) {
  return guarded<BoundaryChange>([&] {
    BoundaryChange result;
    impl_->edit([&](Snapshot& s) { result = impl_->regroup(s, op, ids); });
    return result;
  });
}

BoundaryChange ImportDraft::Impl::regroup(Snapshot& s, BoundaryEdit op, std::span<const std::string> ids) const {
  const auto& parents = scan.parents;
  const auto count = parents.size();
  const auto invalid = error("am.import.draft.boundary");
  if (ids.empty()) throw invalid;
  std::set<std::size_t> targets;
  for (const auto& key : ids) {
    const auto it = nodes.find(key);
    if (it == nodes.end() || node(it->second).at("kind") != "directory" ||
        node(it->second).at("status") != "available") throw error("am.import.draft.folder", key);
    const auto i = it->second;
    if (op == BoundaryEdit::attach_to_parent && parents[i] == i) throw invalid;
    targets.insert(op == BoundaryEdit::attach_to_parent ? parents[i] : i);
  }

  // Native parent indices avoid both string prefix collisions and ambiguity
  // between distinct raw names that have the same repaired display text.
  std::vector<std::size_t> target(count, count), branch(count, count);
  auto useful = scan.payload;
  for (std::size_t i = 0; i < count; ++i) {
    if (targets.contains(i)) {
      if (parents[i] != i && target[parents[i]] != count) throw invalid;
      target[i] = i;
    } else if (parents[i] != i && target[parents[i]] != count) {
      target[i] = target[parents[i]];
      branch[i] = parents[i] == target[i] ? i : branch[parents[i]];
    }
  }

  // Keep each archive subtree (including every inactive nested decision) with
  // its filesystem input. The immutable archive tables are never rebuilt.
  std::map<std::size_t, const J*> files, volumes;
  std::map<std::size_t, std::size_t> head;
  std::map<std::size_t, std::vector<const J*>> nested;
  std::map<std::size_t, std::vector<std::size_t>> old_members;
  std::set<std::size_t> removed;
  for (std::size_t ci = 0; ci < s.candidates.size(); ++ci) {
    const auto& c = s.candidates[ci];
    if (c.at("kind") == "ready_asset") continue;
    std::set<std::size_t> owners;
    auto claim = [&](const std::string& key) {
      const auto i = nodes.at(key);
      owners.insert(target[i]);
      if (target[i] != count) old_members[ci].push_back(i);
      return i;
    };
    for (const auto& d : c.at("directories")) claim(d);
    for (const auto& e : c.at("entries")) {
      if (e.contains("node")) files.emplace(claim(e.at("node")), &e);
      else {
        const auto& record = data.value.at("archive_entries").at(records.at(entry_id(e)));
        const auto i = nodes.at(top.at(record.at("archive")));
        nested[i].push_back(&e);
      }
    }
    if (owners.size() > 1) throw invalid;  // Never cut through a neighbouring candidate.
    if (owners.empty() || *owners.begin() == count) continue;
    removed.insert(ci);
    for (const auto& v : c.at("volume_sets")) {
      const auto first = nodes.at(v.at("members").at(0));
      volumes.emplace(first, &v);
      for (const auto& member : v.at("members")) head.emplace(nodes.at(member), first);
    }
  }

  for (auto i = count; i-- > 0;) {
    if (target[i] == count || ready.contains(id(i))) continue;
    if (useful[i]) useful[parents[i]] = true;
  }
  std::map<std::size_t, Group> groups;
  std::set<std::size_t> split;
  std::set<std::string> retained;
  std::vector<BoundaryDetail> details;
  for (const auto& d : s.boundaries)
    if (target[nodes.at(d.node)] == count) details.push_back(d);
  for (std::size_t i = 0; i < count; ++i) {
    auto base = target[i];
    if (base == count || ready.contains(id(i))) continue;
    if (op == BoundaryEdit::split) {
      if (i == base) continue;
      base = branch[i];
      if (!useful[base]) {
        if (node(i).at("kind") == "file")
          details.push_back({id(i), {}, BoundaryReason::outside, 0, 0, 1});
        continue;
      }
      if (node(base).at("kind") == "directory") split.insert(target[i]);
      else if (head.contains(base)) base = head.at(base);
    }
    auto& g = groups[base];
    g.members.push_back(i);
  }
  for (auto i : targets) {
    if (!useful[i] || (op == BoundaryEdit::split && !split.contains(i))) throw invalid;
    if (op == BoundaryEdit::split) details.push_back({id(i), {}, BoundaryReason::manual});
  }
  BoundaryChange result;
  J next = J::array();
  std::map<std::size_t, std::size_t> unchanged;
  for (auto& [ci, members] : old_members) {
    std::sort(members.begin(), members.end());
    if (!members.empty()) unchanged[members.front()] = ci;
  }
  std::set<std::size_t> changed;
  for (const auto& [base, group] : groups) {
    const auto first = group.members.front();
    if (unchanged.contains(first) && old_members.at(unchanged.at(first)) == group.members) {
      const auto ci = unchanged.at(first);
      removed.erase(ci);
      const auto& c = s.candidates[ci];
      for (const auto& d : s.boundaries)
        if (c.at("id") == d.candidate) details.push_back(d);
      continue;
    }
    changed.insert(target[base]);
    const auto key = "draft-" + std::to_string(++s.edits.serial);
    const auto& root = node(base);
    const bool loose = root.at("kind") != "directory";
    J c{{"id", key}, {"kind", "new_asset"}, {"root", root.at("root")},
        {"base_path", loose ? "" : root.at("path").get<std::string>()}, {"title_hint", root.at("name")},
        {"context", J::object()}, {"confidence", loose ? "low" : "high"},
        {"reasons", J::array({loose ? "loose_file_in_context" : "user_single"})}};
    for (const auto* field : {"inputs", "entries", "directories", "volume_sets", "suggested_links",
                              "filtered_links", "matches", "warnings"}) c[field] = J::array();
    if (!source_kind.empty()) {
      auto& sources = c["context"]["sources"] = J::array();
      for (auto p = parents[base]; parents[p] != p; p = parents[p])
        sources.push_back({{"kind", source_kind}, {"name", node(p).at("name")}, {"confirmed", false}});
      std::reverse(sources.begin(), sources.end());
    }
    auto input = [&](std::string_view kind, J objects) {
      auto& inputs = c["inputs"];
      inputs.push_back({{"kind", kind}, {"objects", std::move(objects)},
                        {"id", key + "." + std::to_string(inputs.size())}});
    };
    J free = J::array();
    std::map<std::string, std::string> paths;
    for (auto i : group.members) {
      const auto& n = node(i);
      const auto nid = id(i);
      if (n.at("status") == "unavailable") add(c["reasons"], "has_unavailable");
      if (n.at("kind") == "directory") {
        c["directories"].push_back(nid);
        if (n.value("empty", false) || n.at("status") == "unavailable") free.push_back({{"node", nid}});
        continue;
      }
      const auto path = n.at("path").get<std::string>();
      const auto [where, inserted] = paths.emplace(take(unicode::simple_casefold(path)), path);
      if (!inserted && where->second != path) add(c["warnings"], "case_collision");
      retained.insert(nid);
      if (files.contains(i)) c["entries"].push_back(*files.at(i));
      else if (detached.contains(nid)) c["entries"].push_back(detached.at(nid));
      else c["entries"].push_back({{"node", nid}, {"decision", "include"}});
      if (const auto [begin, end] = links.equal_range(nid); begin != end)
        for (auto it = begin; it != end; ++it)
          c[it->second.at("ad").get<bool>() ? "filtered_links" : "suggested_links"].push_back(it->second);
      if (head.contains(i)) {
        if (head.at(i) != i) continue;
        const auto& v = *volumes.at(i);
        c["volume_sets"].push_back(v);
        input("multivolume_archive", J::array({{{"volume_set", v.at("id")}}}));
        if (v.at("confirmed") == false) add(c["reasons"], "volume_set_unconfirmed");
      } else if (n.value("detected", "").starts_with("archive.")) {
        input("archive", J::array({{{"node", nid}}}));
      } else if (n.at("kind") == "file" || n.at("status") == "unavailable") {
        free.push_back({{"node", nid}});
      }
    }
    if (!free.empty()) input(loose ? "file" : "directory", std::move(free));
    for (auto i : group.members) {
      if (!nested.contains(i)) continue;
      for (const auto* e : nested.at(i)) {
        retained.insert(entry_id(*e));
        c["entries"].push_back(*e);
      }
    }
    for (auto index : candidate_archives(c)) {
      const auto& a = s.archives.at(index);
      if (a.at("status") != "listed")
        add(c["reasons"], a.at("status") == "limit_exceeded" ? "archive_limit_exceeded" : "archive_unreadable");
      if (a.contains("name_encoding") && a.at("name_encoding").at("basis") == "heuristic")
        add(c["reasons"], a.at("name_encoding").at("decision") == "ask" ? "name_encoding_ambiguous" : "name_encoding_guessed");
    }
    resolve(s, c);
    details.push_back({id(base), key, loose ? BoundaryReason::loose : BoundaryReason::manual});
    result.created.push_back(key);
    next.push_back(std::move(c));
  }
  if (changed != targets) throw invalid;
  for (std::size_t i = 0; i < s.candidates.size(); ++i) {
    auto& c = s.candidates[i];
    if (!removed.contains(i)) {
      next.push_back(std::move(c));
      continue;
    }
    const auto key = c.at("id").get<std::string>();
    result.removed.push_back(key);
    if (s.edits.decisions.erase(key)) result.reset_candidates.push_back(key);
    for (const auto& e : c.at("entries")) {
      const auto entry = entry_id(e);
      if (!retained.contains(entry) && s.edits.entries.erase(entry)) result.reset_entries.push_back(entry);
    }
  }
  s.edits.stale = true;
  s.boundaries = std::move(details);
  s.candidates = std::move(next);
  return result;
}

const std::optional<MatchStamp>& ImportDraft::matched_at() const noexcept { return impl_->edits.stamp; }
Result<bool> ImportDraft::matches_current() const {
  return guarded<bool>([&] {
    if (!matched_at() || impl_->edits.stale) return false;
    return *matched_at() == take(current_match_stamp(*impl_->matching.library));
  });
}

namespace {
// A shared file or an exact overlap score is not evidence that two whole
// candidates are identical. Compare complete sets, manifests or all inputs.
bool duplicate(const J& c, const J& match) {
  std::set<std::string> exact;
  for (const auto& e : match.at("evidence")) {
    if (e.at("kind") == "same_revision_same_content" || e.at("kind") == "set_equal") return true;
    if (e.at("method") == "sha256_input" && e.contains("node")) exact.insert(e.at("node"));
  }
  if (exact.empty()) return false;
  for (const auto& input : c.at("inputs"))
    for (const auto& o : input.at("objects")) {
      if (o.contains("node")) {
        if (!exact.contains(o.at("node"))) return false;
      } else {
        for (const auto& v : c.at("volume_sets"))
          if (v.at("id") == o.at("volume_set"))
            for (const auto& member : v.at("members"))
              if (!exact.contains(member)) return false;
      }
    }
  return true;
}
}  // namespace

MatchKind match_kind(const PlanJson& candidate, const PlanJson& match) {
  bool weak = true;
  for (const auto& e : match.at("evidence")) {
    if (e.at("method") == "same_asset_id") return MatchKind::existing_asset;
    if (e.at("method") != "name_size") weak = false;
  }
  if (weak) return MatchKind::name_size;
  return duplicate(candidate, match) ? MatchKind::duplicate : MatchKind::possible;
}

Result<RematchResult> ImportDraft::rematch(std::stop_token stop) {
  return guarded<RematchResult>([&] {
    if (!impl_->matching.library) throw error("am.import.library_unavailable");
    if (stop.stop_requested()) throw error("am.import.cancelled", {}, Errc::cancelled);
    auto request = impl_->matching;
    request.stop = stop;
    auto& current = impl_->data.value;
    SourceInventory next{current, {}, impl_->data.payload_dir};
    auto& candidates = next.value.at("candidates");
    for (auto& c : candidates) c["matches"] = J::array();
    impl_->project_entries(next);
    MatchStamp stamp;
    take(match_candidates(next, request, &stamp));
    RematchResult changes;
    for (std::size_t i = 0; i < candidates.size(); ++i) {
      auto& c = candidates[i];
      const auto& prior = current.at("candidates").at(i);
      const auto key = c.at("id").get<std::string>();
      const auto decision = impl_->edits.decisions.find(key);
      const bool decided = decision != impl_->edits.decisions.end() &&
                           (decision->second.action || decision->second.confirmed);
      if (decided) c["action"] = prior.at("action");
      bool added = false, exact = false;
      for (const auto& m : c.at("matches")) {
        const auto& old = prior.at("matches");
        auto found = std::find_if(old.begin(), old.end(), [&](const auto& row) {
          return row.at("asset_id") == m.at("asset_id");
        });
        if (found == old.end() || std::any_of(m.at("evidence").begin(), m.at("evidence").end(),
            [&](const auto& e) { return !contains(found->at("evidence"), e); })) added = true;
        if (decided && duplicate(c, m) && (found == old.end() || !duplicate(prior, *found))) exact = true;
      }
      if (added) changes.new_matches.push_back(key);
      if (exact) changes.exact_after_decision.push_back(key);
    }
    if (stop.stop_requested()) throw error("am.import.cancelled", {}, Errc::cancelled);
    for (std::size_t i = 0; i < candidates.size(); ++i) {
      auto& destination = current.at("candidates")[i];
      destination.at("matches").swap(candidates[i].at("matches"));
      destination.at("action").swap(candidates[i].at("action"));
    }
    current.at("scan").at("matching").swap(next.value.at("scan").at("matching"));
    impl_->edits.stamp = std::move(stamp);
    impl_->edits.stale = false;
    return changes;
  });
}
}  // namespace am::import
