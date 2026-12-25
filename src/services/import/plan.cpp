#include <algorithm>
#include <charconv>
#include <cmath>
#include <jsoncons/json.hpp>
#include <jsoncons_ext/jsonschema/jsonschema.hpp>
#include <map>
#include <regex>
#include <set>

#include "am/domain/manifest/codec.hpp"
#include "am/foundation/json_text.hpp"
#include "am/services/import/exclusion_rules.hpp"
#include "am/services/import/scan.hpp"
#include "am/services/import/plan_view.hpp"
#include "detail.hpp"
#include "active_archives.hpp"
#ifdef AM_IMPORT_STAGE_PROBES
#include "stage_probe.hpp"
#endif
#include "import_schema.hpp"
#include "import_schema_v2.hpp"
#include "import_schema_v3.hpp"
#include "import_schema_v4.hpp"
#include "import_schema_v5.hpp"
#include "import_schema_v6.hpp"
#include <iomanip>
#include "am/foundation/text_encoding.hpp"

namespace am::import {
namespace {
using namespace detail;
[[noreturn]] void invalid(const std::string& at) { throw error("am.import.plan_invalid", at); }
std::string text(const PlanJson& j, const char* key) { return j.at(key).get<std::string>(); }
std::string unhex(std::string_view value) {
  std::string out;
  auto digit=[](char c){return c<='9'?c-'0':c-'a'+10;};
  for(std::size_t i=0;i<value.size();i+=2)out.push_back(static_cast<char>((digit(value[i])<<4)|digit(value[i+1])));
  return out;
}
struct SkipSources {std::set<std::string> unreadable_nodes,unconfirmed_sets;};
SkipSources skip_sources(const PlanJson& value) {
  SkipSources out;if(value.value("version",5U)<4)return out;
  for(const auto& archive:value.at("archives"))if(archive.contains("node") && archive.at("status")=="unreadable")
    out.unreadable_nodes.insert(text(archive,"node"));
  for(const auto& candidate:value.at("candidates"))for(const auto& set:candidate.at("volume_sets"))
    if(set.at("confirmed")==false)out.unconfirmed_sets.insert(text(set,"id"));
  return out;
}
bool skip_without_matches(const PlanJson& candidate,const SkipSources& sources) {
  bool any=false;
  for(const auto& input:candidate.at("inputs"))for(const auto& object:input.at("objects")) {
    any=true;
    if(object.contains("node")) {if(!sources.unreadable_nodes.contains(text(object,"node")))return false;}
    else if(!sources.unconfirmed_sets.contains(text(object,"volume_set")))return false;
  }
  return any;
}
void decimal(const PlanJson& value, const std::string& at) {
  auto v = value.get<std::string>();
  std::uint64_t number = 0;
  const auto result = std::from_chars(v.data(), v.data() + v.size(), number);
  if (result.ec != std::errc{} || result.ptr != v.data() + v.size()) invalid(at);
}
// Only direct members of items in these exact arrays were checked as raw hex.
struct RawField {
  const PlanJson* array;
  std::string name;
};
jsoncons::json schema_json(const PlanJson& value, const std::vector<RawField>& raw_fields,
                           const PlanJson* parent_array = nullptr) {
  if (value.is_object()) {
    jsoncons::json out(jsoncons::json_object_arg);
    for (auto it=value.begin();it!=value.end();++it) {
      const bool compact = parent_array && it->is_string() &&
          std::any_of(raw_fields.begin(), raw_fields.end(), [&](const RawField& field) {
            return field.array == parent_array && field.name == it.key();
          });
      out.insert_or_assign(it.key(), compact ? jsoncons::json("00") : schema_json(it.value(), raw_fields));
    }
    return out;
  }
  if (value.is_array()) {
    jsoncons::json out(jsoncons::json_array_arg);
    for (const auto& item:value) out.push_back(schema_json(item, raw_fields, &value));
    return out;
  }
  if(value.is_string())return jsoncons::json(value.get_ref<const std::string&>());
  if(value.is_boolean())return jsoncons::json(value.get<bool>());
  if(value.is_number_unsigned())return jsoncons::json(value.get<std::uint64_t>());
  if(value.is_number_integer())return jsoncons::json(value.get<std::int64_t>());
  if(value.is_number_float())return jsoncons::json(value.get<double>());
  return jsoncons::json::null();
}
std::vector<RawField> check_raw_fields(const PlanJson& instance,const PlanJson& normative,bool v2) {
  // Preserve field-major diagnostic order independently of JSON object traversal.
  std::vector<RawField> checked;
  std::vector<std::string_view> fields(plan_raw_schema_fields.begin(),plan_raw_schema_fields.end());
  if(v2) fields.push_back(plan_archive_raw_schema_field);
  for(const auto location:fields) {
    const std::string pointer(location);
    const auto& spec=normative.at(PlanJson::json_pointer(pointer));
    // Fail closed if a future schema adds a constraint this linear check cannot enforce.
    for(auto it=spec.begin();it!=spec.end();++it)
      if(it.key()!="type" && it.key()!="pattern" && it.key()!="minLength" && it.key()!="maxLength" && it.key()!="description" && it.key()!="title" && it.key()!="$comment") invalid(pointer);
    const bool empty_allowed=spec.at("pattern")=="^([0-9a-f]{2})*$";
    if((!empty_allowed && spec.at("pattern")!="^([0-9a-f]{2})+$") || spec.at("type")!="string") invalid(pointer);
    const auto begin=std::string("/properties/").size();
    const auto section=pointer.substr(begin,pointer.find('/',begin)-begin);
    const auto field=pointer.substr(pointer.rfind('/')+1);
    if(!instance.is_object() || !instance.contains(section) || !instance.at(section).is_array()) continue;
    const auto& items = instance.at(section);
    for(std::size_t i=0;i<items.size();++i) {
      const auto& item=items.at(i);
      if(!item.is_object() || !item.contains(field) || !item.at(field).is_string()) continue;
      const auto& raw=item.at(field).get_ref<const std::string&>();
      const auto at="/"+section+"/"+std::to_string(i)+"/"+field;
      if((raw.empty() && !empty_allowed) || raw.size()%2 || raw.find_first_not_of("0123456789abcdef")!=std::string::npos) invalid(at);
      if(spec.contains("minLength") && raw.size()<spec.at("minLength").get<std::size_t>()) invalid(at);
      if(spec.contains("maxLength") && raw.size()>spec.at("maxLength").get<std::size_t>()) invalid(at);
    }
    checked.push_back({&items, field});
  }
  return checked;
}
}  // namespace
bool ImportProfile::uses_payload_dir() const {
  const auto boundaries = settings.find("boundaries");
  return boundaries != settings.end() && boundaries->value("candidate", "") == "payload_dir";
}
Result<void> validate_profile(const ImportProfile& profile) {
  try {
    auto bad = [](const std::string& path) { throw error("am.import.profile_invalid", path); };
    const auto& p = profile.settings;
    const std::map<std::string, std::map<std::string, char>> sections{
        {"boundaries", {{"candidate", 's'}, {"context_levels", 'n'}, {"parts", 'a'}, {"payload_extensions", 'a'}}},
        {"provenance", {{"parent_as", 's'}, {"url_files", 's'}, {"url_ad_patterns", 'a'}}},
        {"nested", {{"action", 's'}, {"max_depth", 'p'}}},
        {"exclusions", {{"rules", 'a'}}},
        {"previews", {{"primary", 'a'}}},
        {"groups", {{"hints", 'a'}}},
        {"mode", {{"strict", 'b'}}},
        {"volumes",
         {{"rar_part", 'b'},
          {"rar_old", 'b'},
          {"split_numeric", 'b'},
          {"zip_split", 'b'},
          {"copy_suffix", 'b'},
          {"copy_suffix_extensions", 'a'}}},
        {"limits",
         {{"max_entries", 'p'},
          {"max_unpacked_bytes", 'p'},
          {"max_ratio", 'r'},
          {"max_seconds_per_container", 'p'},
          {"max_temp_bytes", 'p'}}}};
    if (!p.is_object()) bad("");
    for (auto it = p.begin(); it != p.end(); ++it) {
      const auto path = "/" + it.key();
      if (it.key() == "id") {
        if (!it->is_string() || it->get_ref<const std::string&>().empty()) bad(path);
        continue;
      }
      if (it.key() == "version") {
        if (!it->is_number_integer() || *it != 1) bad(path);
        continue;
      }
      const auto section = sections.find(it.key());
      if (section == sections.end() || !it->is_object()) bad(path);
      for (auto value = it->begin(); value != it->end(); ++value) {
        const auto key = section->second.find(value.key());
        const auto at = path + "/" + value.key();
        if (key == section->second.end()) bad(at);
        switch (key->second) {
          case 's':
            if (!value->is_string()) bad(at);
            break;
          case 'b':
            if (!value->is_boolean()) bad(at);
            break;
          case 'n':
          case 'p':
            if (!value->is_number_integer() || *value < 0 || (key->second == 'p' && *value == 0)) bad(at);
            break;
          case 'r':
            if (!value->is_number() || !std::isfinite(value->get<double>()) || *value <= 0) bad(at);
            break;
          case 'a':
            if (!value->is_array()) bad(at);
            for (const auto& item : *value)
              if (!item.is_string()) bad(at);
            break;
        }
      }
    }
    if (!p.contains("id")) bad("/id");
    if (!p.contains("version")) bad("/version");
    if (p.contains("boundaries")) {
      const auto strategy = p["boundaries"].value("candidate", std::string("root"));
      if (strategy != "root" && strategy != "leaf_dir_with_payload" && strategy != "payload_dir") bad("/boundaries/candidate");
    }
    if (p.contains("provenance")) {
      const auto urls = p["provenance"].value("url_files", std::string("suggest"));
      if (urls != "suggest" && urls != "ignore") bad("/provenance/url_files");
      if (p["provenance"].contains("url_ad_patterns"))
        for (const auto& item : p["provenance"]["url_ad_patterns"]) {
          auto pattern = item.get<std::string>();
          auto flags = std::regex::ECMAScript;
          if (pattern.starts_with("(?i)")) {
            pattern.erase(0, 4);
            flags |= std::regex::icase;
          }
          try {
            (void)std::regex(pattern, flags);
          } catch (const std::regex_error&) {
            bad("/provenance/url_ad_patterns");
          }
        }
    }
    if (p.contains("exclusions") && p["exclusions"].contains("rules")) {
      const auto known = ExclusionEngine{}.rule_ids();
      for (const auto& id : p["exclusions"]["rules"])
        if (std::find(known.begin(), known.end(), id.get<std::string>()) == known.end()) bad("/exclusions/rules");
    }
    if (p.contains("nested") && p["nested"].contains("action")) {
      const auto action = p["nested"]["action"].get<std::string>();
      if (action != "expand" && action != "extract" && action != "preserve" && action != "exclude")
        bad("/nested/action");
    }
    if (profile.sha256.size() != 64 || profile.sha256.find_first_not_of("0123456789abcdef") != std::string::npos)
      bad("/sha256");
    return {};
  } catch (const Error& e) {
    return e;
  } catch (const std::exception&) {
    return error("am.import.profile_invalid");
  } catch (...) {
    return error("am.import.profile_invalid");
  }
}
std::string serialize_plan(const ImportPlan& plan) noexcept {
  try {
    return plan.value.dump(2) + '\n';
  } catch (...) {
    return {};
  }
}
Result<void> validate_plan(const ImportPlan& plan) {
  try {
    const auto& value = plan.value;
    const bool v6=value.is_object() && value.contains("version") && value.at("version")==6;
    const bool v5=v6 || (value.is_object() && value.contains("version") && value.at("version")==5);
    const bool v4=v5 || (value.is_object() && value.contains("version") && value.at("version")==4);
    const bool v3=v4 || (value.is_object() && value.contains("version") && value.at("version")==3);
    // v2 and v3 share the archive structure; v3 adds nested archives and expand decisions.
    const bool v2=v3 || (value.is_object() && value.contains("version") && value.at("version")==2);
    static const auto normative_v1=PlanJson::parse(import_schema), normative_v2=PlanJson::parse(import_schema_v2),
      normative_v3=PlanJson::parse(import_schema_v3), normative_v4=PlanJson::parse(import_schema_v4), normative_v5=PlanJson::parse(import_schema_v5), normative_v6=PlanJson::parse(import_schema_v6);
    static const auto schema_v1=jsoncons::jsonschema::make_json_schema(jsoncons::json::parse(import_schema));
    static const auto schema_v2=jsoncons::jsonschema::make_json_schema(jsoncons::json::parse(import_schema_v2));
    static const auto schema_v3=jsoncons::jsonschema::make_json_schema(jsoncons::json::parse(import_schema_v3));
    static const auto schema_v4=jsoncons::jsonschema::make_json_schema(jsoncons::json::parse(import_schema_v4));
    static const auto schema_v5=jsoncons::jsonschema::make_json_schema(jsoncons::json::parse(import_schema_v5));
    static const auto schema_v6=jsoncons::jsonschema::make_json_schema(jsoncons::json::parse(import_schema_v6));
    const auto& schema=v6?schema_v6:v5?schema_v5:v4?schema_v4:v3?schema_v3:v2?schema_v2:schema_v1;
    std::optional<std::string> problem;
    const auto& normative = v6?normative_v6:v5?normative_v5:v4?normative_v4:v3?normative_v3:v2?normative_v2:normative_v1;
    const auto raw_fields = check_raw_fields(value, normative, v2);
    schema.validate(schema_json(value, raw_fields), [&](const jsoncons::jsonschema::validation_message& message) {
      problem = message.instance_location().string();
      // Conditional v5 encoding constraints wrap the useful field error in
      // an aggregate diagnostic. Keep the field pointer for the plan editor.
      if(v5 && problem->starts_with("/archives/") && problem->ends_with("/name_encoding")) {
        auto field_pointer=[](auto&& self,const jsoncons::jsonschema::validation_message& m)->std::string {
          auto pointer=m.instance_location().string();
          for(const auto& detail:m.details()) {
            auto child=self(self,detail);
            if(child.starts_with(pointer) && child.size()>pointer.size())pointer=std::move(child);
          }
          return pointer;
        };
        problem=field_pointer(field_pointer,message);
      }
      return jsoncons::jsonschema::walk_state::abort;
    });
#ifdef AM_IMPORT_STAGE_PROBES
    probe::mark("plan.schema");
#endif
    if (problem) invalid(*problem);
    if(v6) {
      const auto& params=value.at("scan").at("matching").at("params");
      if(params.at("min_jaccard").get<double>()>params.at("near_jaccard").get<double>()) invalid("/scan/matching/params/near_jaccard");
      if(params.at("min_crc_overlap").get<double>()>params.at("near_crc_overlap").get<double>()) invalid("/scan/matching/params/near_crc_overlap");
    }
    if(v2) for(const auto key:{"max_entries","max_unpacked_bytes","max_seconds_per_container","max_temp_bytes"})
      decimal(value.at("profile").at("limits").at(key),std::string("/profile/limits/")+key);
    if(v3) decimal(value.at("profile").at("limits").at("max_depth"),"/profile/limits/max_depth");
    std::map<std::string, std::size_t> nodes;
    for (std::size_t i = 0; i < value["nodes"].size(); ++i) {
      const auto& n = value["nodes"][i];
      const auto at = "/nodes/" + std::to_string(i);
      if (!nodes.emplace(text(n, "id"), i).second) invalid(at + "/id");
      if (n["root"].get<std::size_t>() >= value["roots"].size()) invalid(at + "/root");
      if (n.contains("size")) decimal(n["size"], at + "/size");
      if (n.contains("mtime_ns")) {
        const auto v = n["mtime_ns"].get<std::string>();
        std::int64_t number = 0;
        const auto r = std::from_chars(v.data(),v.data()+v.size(),number);
        if (r.ec != std::errc{} || r.ptr != v.data()+v.size()) invalid(at + "/mtime_ns");
      }
      if (n["kind"] == "file" && n["status"] == "available" && (!n.contains("size") || !n.contains("mtime_ns")))
        invalid(at);
      if (n["status"] == "unavailable" && !n.contains("problem")) invalid(at + "/problem");
    }
    auto node = [&](const std::string& id, const std::string& at) -> const PlanJson& {
      auto it = nodes.find(id);
      if (it == nodes.end()) invalid(at);
      return value["nodes"][it->second];
    };
    std::map<std::string,std::vector<std::string>> all_sets;
    std::set<std::string> set_members;
    if(v4) for(std::size_t ci=0;ci<value["candidates"].size();++ci) {
      const auto& candidate=value["candidates"][ci];
      for(std::size_t vi=0;vi<candidate["volume_sets"].size();++vi) {
        const auto& set=candidate["volume_sets"][vi];
        const auto at="/candidates/"+std::to_string(ci)+"/volume_sets/"+std::to_string(vi);
        const auto id=text(set,"id");
        auto members=set.at("members").get<std::vector<std::string>>();
        if(members.empty() || !all_sets.emplace(id,members).second) invalid(at);
        set_members.insert(members.begin(),members.end());
      }
    }
    // An archive is keyed by its filesystem node (top level) or by the record that contains it (nested, v3).
    std::map<std::string,std::size_t> archives,archive_entries;
    std::map<std::string,std::string> archive_root;  // archive key -> top-level node id
    std::map<std::string,std::uint64_t> archive_depth;
    std::map<std::string,std::set<std::uint64_t>> archive_indices;
    std::map<std::string,std::vector<std::size_t>> legacy_entries;
    if(v2) {
      for(std::size_t i=0;i<value["archive_entries"].size();++i)
        if(!archive_entries.emplace(text(value["archive_entries"][i],"id"),i).second) invalid("/archive_entries/"+std::to_string(i)+"/id");
      for(std::size_t i=0;i<value["archives"].size();++i) {
        const auto& a=value["archives"][i]; const auto at="/archives/"+std::to_string(i);
        for(const auto key:{"entry_count","comment_length","encrypted_entries","unsupported_entries"})
          if(a.contains(key) && !a.at(key).is_number_integer()) invalid(at+"/"+key);
        if(a.contains("node")) {
          const auto id=text(a,"node");
          if(!archives.emplace(id,i).second || node(id,at+"/node")["kind"]!="file") invalid(at+"/node");
          if(v4 && set_members.contains(id)) invalid(at+"/node");
          if(v3 && a.at("depth")!=1) invalid(at+"/depth");
          archive_root[id]=id; archive_depth[id]=1;
        } else if(v4 && a.contains("volume_set")) {
          const auto id=text(a,"volume_set");
          const auto found=all_sets.find(id);
          if(found==all_sets.end() || !archives.emplace(id,i).second) invalid(at+"/volume_set");
          const auto& members=found->second;
          if(a.at("depth")!=1) invalid(at+"/depth");
          if(a.at("volumes").size()!=members.size()) invalid(at+"/volumes");
          bool unused=false;std::size_t used=0;
          for(std::size_t vi=0;vi<a.at("volumes").size();++vi) {
            const auto& volume=a.at("volumes")[vi];const auto vat=at+"/volumes/"+std::to_string(vi);
            if(volume.at("index")!=vi) invalid(vat+"/index");
            const auto member=text(volume,"node");
            if(member!=members[vi] || node(member,vat+"/node")["kind"]!="file") invalid(vat+"/node");
            decimal(volume.at("size"),vat+"/size");
            if(node(member,vat+"/node").contains("size") && node(member,vat+"/node").at("size")!=volume.at("size")) invalid(vat+"/size");
            if(volume.at("used")==true) {if(unused) invalid(vat+"/used");++used;} else unused=true;
          }
          if(a.at("status")=="listed" && !used) invalid(at+"/volumes");
          archive_root[id]=members.front();archive_depth[id]=1;
        } else {
          // The parent archive must precede its nested archive, which also rules out reference cycles.
          const auto id=text(a,"entry");
          const auto parent=archive_entries.find(id);
          if(parent==archive_entries.end()) invalid(at+"/entry");
          const auto& record=value["archive_entries"][parent->second];
          const auto owner=text(record,"archive");
          if(!archives.contains(owner) || record["kind"]!="file" || record["status"]!="available" || !archives.emplace(id,i).second) invalid(at+"/entry");
          if(a.at("depth")!=archive_depth.at(owner)+1) invalid(at+"/depth");
          if(a["status"]=="listed" && (!a.contains("sha256") || !a.contains("access"))) invalid(at+"/sha256");
          archive_root[id]=archive_root.at(owner); archive_depth[id]=archive_depth.at(owner)+1;
        }
        if(a["status"]!="listed" && !a.contains("problem")) invalid(at+"/problem");
      }
      for(std::size_t i=0;i<value["archive_entries"].size();++i) {
        const auto& e=value["archive_entries"][i]; const auto at="/archive_entries/"+std::to_string(i);
        const auto archive=text(e,"archive");
        if(!archives.contains(archive)) invalid(at+"/archive");
        if(!e["index"].is_number_unsigned() && !e["index"].is_number_integer()) invalid(at+"/index");
        const auto index=e["index"].get<std::uint64_t>();
        if(!archive_indices[archive].insert(index).second || index>=value["archives"][archives.at(archive)]["entry_count"].get<std::uint64_t>()) invalid(at+"/index");
        decimal(e["size"],at+"/size");
        if(e.contains("compressed_size")) decimal(e["compressed_size"],at+"/compressed_size");
        if(v4) {
          const auto container=value["archives"][archives.at(archive)].value("container",std::string{});
          const auto encoding=text(e,"name_encoding");
          if(container=="zip") {if(!e.contains("method") || e.contains("method_name")) invalid(at+"/method");}
          else {
            if(!e.contains("method_name") || e.contains("method")) invalid(at+"/method_name");
            const bool valid=container=="rar4"?(encoding=="unicode(rar4)" || encoding=="rar4(engine-default)"):
              container=="rar5"?encoding=="utf-8(rar5)":container=="7z" && encoding=="utf-16le(7z)";
            if(!valid) invalid(at+"/name_encoding");
          }
        }
        if(e["status"]=="unavailable" && !e.contains("problem")) invalid(at+"/problem");
        if(v5 && value["archives"][archives.at(archive)].value("container",std::string{})=="zip") {
          const auto encoding=text(e,"name_encoding");
          if(encoding!="utf-8(bit11)" && encoding!="utf-8(0x7075)") {
            const auto raw=unhex(text(e,"path_raw"));
            if(!text::is_ascii({reinterpret_cast<const std::uint8_t*>(raw.data()),raw.size()}))legacy_entries[archive].push_back(i);
          }
        }
      }
      for(const auto& [id,index]:archives) {
        const auto& a=value["archives"][index];
        if(a["status"]=="listed" && archive_indices[id].size()!=a["entry_count"].get<std::uint64_t>())
          invalid("/archives/"+std::to_string(index)+"/entry_count");
        if(!v5)continue;
        const auto at="/archives/"+std::to_string(index)+"/name_encoding";
        const auto& legacy=legacy_entries[id];
        if(legacy.empty()) {if(a.contains("name_encoding"))invalid(at);continue;}
        if(!a.contains("name_encoding"))invalid(at);
        const auto& encoding=a.at("name_encoding");
        const auto basis=text(encoding,"basis");
        if(encoding.at("legacy_count")!=legacy.size())invalid(at+"/legacy_count");
        if(encoding.at("exact")!=(basis=="valid_utf8"))invalid(at+"/exact");
        if((basis=="heuristic" && !encoding.contains("margin")) || (basis=="valid_utf8" && encoding.contains("margin")))invalid(at+"/margin");
        if(basis!="heuristic" && !encoding.contains("chosen"))invalid(at+"/chosen");
        if(basis=="valid_utf8" && (encoding.at("chosen")!="utf-8" || encoding.at("decision")!="auto"))invalid(at);
        if(basis=="heuristic" && encoding.at("decision")=="auto" && !encoding.contains("chosen"))invalid(at+"/chosen");
        std::optional<text::Codepage> chosen;
        if(encoding.contains("chosen"))chosen=text::codepage_from_name(text(encoding,"chosen"));
        else if(!encoding.at("alternatives").empty())chosen=text::codepage_from_name(text(encoding.at("alternatives")[0],"encoding"));
        if(!chosen)invalid(at+"/chosen");
        for(const auto ei:legacy) {
          const auto& e=value["archive_entries"][ei];const auto raw=unhex(text(e,"path_raw"));std::string decoded;
          if(!text::decode_strict({reinterpret_cast<const std::uint8_t*>(raw.data()),raw.size()},*chosen,decoded))invalid(at+"/chosen");
          const auto expected=std::string(text::codepage_name(*chosen))+(basis=="valid_utf8"?"(valid)":"(heuristic)");
          if(basis!="user" && (e.at("name_encoding")!=expected || e.at("encoding_exact")!=(basis=="valid_utf8")))
            invalid("/archive_entries/"+std::to_string(ei)+"/name_encoding");
        }
      }
    }
    const auto skippable=skip_sources(value);
    std::map<std::string, std::size_t> owners;
    std::set<std::string> candidates, inputs, volume_ids;
    for (std::size_t ci = 0; ci < value["candidates"].size(); ++ci) {
      const auto& c = value["candidates"][ci];
      const auto at = "/candidates/" + std::to_string(ci);
      if (!candidates.insert(text(c, "id")).second) invalid(at + "/id");
      if (c["root"].get<std::size_t>() >= value["roots"].size()) invalid(at + "/root");
      auto claim = [&](const std::string& id, const std::string& pointer) {
        const auto& n = node(id, pointer);
        if (n["kind"] == "file") {
          const auto [it, added] = owners.emplace(id, ci);
          if (!added && it->second != ci) invalid(pointer);
        }
      };
      std::map<std::string, std::vector<std::string>> sets;
      for (std::size_t vi = 0; vi < c["volume_sets"].size(); ++vi) {
        const auto& v = c["volume_sets"][vi];
        const auto vat = at + "/volume_sets/" + std::to_string(vi);
        if (!volume_ids.insert(text(v, "id")).second) invalid(vat + "/id");
        auto& members = sets[text(v, "id")];
        std::set<std::string> unique;
        for (std::size_t mi = 0; mi < v["members"].size(); ++mi) {
          const auto id = v["members"][mi].get<std::string>();
          const auto mat = vat + "/members/" + std::to_string(mi);
          if (!unique.insert(id).second || node(id, mat)["kind"] != "file") invalid(mat);
          claim(id, mat);
          members.push_back(id);
        }
        if (members.empty()) invalid(vat + "/members");
      }
      std::set<std::string> entries;
      std::map<std::string,std::string> archive_decisions;
      for (std::size_t ei = 0; ei < c["entries"].size(); ++ei) {
        const auto& e = c["entries"][ei];
        if(e.contains("archive_entry")) {
          const auto eat=at+"/entries/"+std::to_string(ei)+"/archive_entry";
          const auto id=text(e,"archive_entry");
          if(!archive_entries.contains(id) || !archive_decisions.emplace(id,eat).second) invalid(eat);
          const auto& source=value["archive_entries"][archive_entries.at(id)];
          if((source["kind"]=="symlink" || source["kind"]=="other") && e["decision"]!="skip") invalid(eat);
          // expand needs a listed nested archive for exactly this record.
          if(e["decision"]=="expand" && (!archives.contains(id) || value["archives"][archives.at(id)]["status"]!="listed"))
            invalid(at+"/entries/"+std::to_string(ei)+"/decision");
          continue;
        }
        if(e["decision"]=="expand") invalid(at+"/entries/"+std::to_string(ei)+"/decision");
        const auto eat = at + "/entries/" + std::to_string(ei) + "/node";
        const auto id = text(e, "node");
        if (!entries.insert(id).second) invalid(eat);
        claim(id, eat);
        if (node(id, eat)["kind"] == "directory") invalid(eat);
        const auto& source = node(id, eat);
        if ((source["kind"] == "symlink" || (source["kind"] == "other" && source["status"] == "available")) &&
            e["decision"] != "skip")
          invalid(eat);
      }
      std::vector<std::string> object_nodes;
      for (std::size_t di = 0; di < c["directories"].size(); ++di) {
        const auto dat = at + "/directories/" + std::to_string(di);
        if (node(c["directories"][di].get<std::string>(), dat)["kind"] != "directory") invalid(dat);
      }
      for (const auto* field : {"suggested_links", "filtered_links"})
        if (c.contains(field))
          for (std::size_t li = 0; li < c[field].size(); ++li)
            node(text(c[field][li], "node"), at + "/" + field + "/" + std::to_string(li) + "/node");
      for (std::size_t ii = 0; ii < c["inputs"].size(); ++ii) {
        const auto& in = c["inputs"][ii];
        const auto iat = at + "/inputs/" + std::to_string(ii);
        if (!inputs.insert(text(in, "id")).second) invalid(iat + "/id");
        for (std::size_t oi = 0; oi < in["objects"].size(); ++oi) {
          const auto& ref = in["objects"][oi];
          const auto oat = iat + "/objects/" + std::to_string(oi);
          if (ref.contains("node")) {
            auto id = text(ref, "node");
            claim(id, oat + "/node");
            object_nodes.push_back(id);
          } else {
            const auto it = sets.find(text(ref, "volume_set"));
            if (it == sets.end()) invalid(oat + "/volume_set");
            object_nodes.insert(object_nodes.end(), it->second.begin(), it->second.end());
          }
        }
      }
      for(const auto& [id,pointer]:archive_decisions) {
        const auto archive=archive_root.at(text(value["archive_entries"][archive_entries.at(id)],"archive"));
        if(std::find(object_nodes.begin(),object_nodes.end(),archive)==object_nodes.end() || c["kind"]=="ready_asset") invalid(pointer);
      }
      if(v2) for(std::size_t i=0;i<value["archive_entries"].size();++i) {
        const auto& e=value["archive_entries"][i];
        if(std::find(object_nodes.begin(),object_nodes.end(),archive_root.at(text(e,"archive")))!=object_nodes.end() && !archive_decisions.contains(text(e,"id")))
          invalid(at+"/entries");
      }
      if (c["kind"] == "ready_asset") {
        if (c["inputs"].size() != 1 || c["inputs"][0]["objects"].size() != 1 ||
            !c["inputs"][0]["objects"][0].contains("node") || object_nodes.size() != 1)
          invalid(at + "/inputs");
        const auto& source = node(object_nodes[0], at + "/inputs");
        if (source["kind"] != "file" || source.value("detected", std::string{}) != "archive.zip")
          invalid(at + "/inputs");
      }
      std::set<std::string> matched_assets;
      for (std::size_t mi = 0; mi < c["matches"].size(); ++mi) {
        const auto& match = c["matches"][mi];
        const auto mat = at + "/matches/" + std::to_string(mi);
        if (v6) {
          if (!matched_assets.insert(text(match,"asset_id")).second) invalid(mat + "/asset_id");
          for (std::size_t ei = 0; ei < match["evidence"].size(); ++ei)
            if (match["evidence"][ei].contains("node"))
              node(text(match["evidence"][ei],"node"), mat + "/evidence/" + std::to_string(ei) + "/node");
        } else if (match.contains("node")) node(text(match,"node"), mat + "/node");
      }
      if (!v6 && c["action"] == "skip" && !(v4 && skip_without_matches(c,skippable))) {
        if (object_nodes.empty()) invalid(at + "/action");
        std::set<std::string> exact;
        for (const auto& match : c["matches"])
          if (match["kind"] == "sha256_input" && match.contains("node")) exact.insert(text(match, "node"));
        for (const auto& id : object_nodes) {
          if (!exact.contains(id)) invalid(at + "/action");
        }
      }
    }
    return {};
  } catch (const Error& e) {
    return e;
  } catch (const std::bad_alloc&) {
    return error("am.import.out_of_memory", {}, Errc::resource_exhausted);
  } catch (const std::exception&) {
    return error("am.import.plan_invalid");
  } catch (...) {
    return error("am.import.plan_invalid");
  }
}
Result<ImportPlan> parse_plan(std::string_view input) {
  try {
    {
      const manifest::CodecLimits limits;
      auto checked = am::json::parse_strict(input, {limits.max_known_depth, limits.max_bytes});
#ifdef AM_IMPORT_STAGE_PROBES
      probe::mark("run.strict");
#endif
      if (!checked) return error("am.import.plan_invalid").caused_by(checked.error());
    }
    ImportPlan plan{PlanJson::parse(input)};
#ifdef AM_IMPORT_STAGE_PROBES
    probe::mark("run.dom");
#endif
    take(validate_plan(plan));
#ifdef AM_IMPORT_STAGE_PROBES
    probe::mark("run.validate");
#endif
    return plan;
  } catch(const Error& e) { return e; }
  catch(const std::bad_alloc&) { return error("am.import.out_of_memory", {}, Errc::resource_exhausted); }
  catch(...) { return error("am.import.plan_invalid"); }
}
Result<void> write_plan(const ImportPlan& plan, std::ostream& sink) {
  try {
    sink << std::setw(2) << plan.value << '\n';
    if (!sink) return error("am.import.output_unavailable", {}, Errc::io_error);
    return {};
  } catch(const Error& e) { return e; }
  catch(const std::bad_alloc&) { return error("am.import.out_of_memory", {}, Errc::resource_exhausted); }
  catch(...) { return error("am.import.output_unavailable", {}, Errc::io_error); }
}

}  // namespace am::import

namespace am::import {
namespace {
std::optional<RawBytes> raw_bytes(const PlanJson& j, const char* field) {
  if (!j.contains(field)) return {};
  const auto encoded = j.at(field).get<std::string>();
  RawBytes out{{},j.value("raw_encoding",std::string{})};
  for (std::size_t i=0;i<encoded.size();i+=2) {
    unsigned byte=0;
    std::from_chars(encoded.data()+i,encoded.data()+i+2,byte,16);
    out.bytes += static_cast<char>(byte);
  }
  return out;
}
template<class T> std::optional<T> integer(const PlanJson& j,const char* key) {
  if (!j.contains(key)) return {};
  const auto s=j.at(key).get<std::string>(); T n{};
  std::from_chars(s.data(),s.data()+s.size(),n); return n;
}
bool inventory_limit(const std::optional<PlanProblem>& problem) {
  return problem && (problem->code == "limit_exceeded" || problem->limit.has_value());
}
PlanProblem read_problem(const PlanJson& j) {
  PlanProblem p{j.at("code"),j.at("message_id")};
  if(j.contains("limit")) p.limit=j.at("limit").get<std::string>();
  if(j.contains("source")) p.source=j.at("source").get<std::string>();
  if(j.contains("effective_value")) p.effective_value=j.at("effective_value").is_string() ?
      j.at("effective_value").get<std::string>() : j.at("effective_value").dump();
  return p;
}
std::filesystem::path native_text(const std::string& display, const std::optional<RawBytes>& raw) {
  if (!raw) {
    if(display.find('\0')!=std::string::npos) throw detail::error("am.import.plan_invalid");
    return std::filesystem::path(std::u8string(display.begin(),display.end()));
  }
#ifdef _WIN32
  if (raw->encoding != "utf-16le" || raw->bytes.size()%2) throw detail::error("am.import.run.source_unavailable");
  std::wstring text;
  for (std::size_t i=0;i<raw->bytes.size();i+=2)
    text+=static_cast<wchar_t>(static_cast<unsigned char>(raw->bytes[i]) |
                             (static_cast<unsigned char>(raw->bytes[i+1])<<8));
  if(text.find(L'\0')!=std::wstring::npos) throw detail::error("am.import.plan_invalid");
  return std::filesystem::path(text);
#else
  if (raw->encoding != "posix") throw detail::error("am.import.run.source_unavailable");
  if(raw->bytes.find('\0')!=std::string::npos) throw detail::error("am.import.plan_invalid");
  return std::filesystem::path(raw->bytes);
#endif
}
}
Result<std::filesystem::path> source_path(const PlanView& plan, const PlanNode& node) {
  try {
    const auto& root=plan.roots().at(node.root);
    auto path=native_text(root.path,root.raw);
    if (!path.is_absolute()) throw detail::error("am.import.plan_invalid");
    for (const auto& part:path.relative_path())
      if (part=="." || part=="..") throw detail::error("am.import.plan_invalid");
    if (!node.path.empty() || node.path_raw) {
      const auto relative=native_text(node.path,node.path_raw);
      if(relative.empty() || relative.has_root_path()) throw detail::error("am.import.plan_invalid");
      for(const auto& component:relative) {
        if(component.empty() || component=="." || component=="..") throw detail::error("am.import.plan_invalid");
#ifdef _WIN32
        if(component.native().find(L':')!=std::wstring::npos) throw detail::error("am.import.plan_invalid");
#endif
      }
      path/=relative;
    }
    return path;
  } catch(const Error& e) { return e; }
  catch(...) { return detail::error("am.import.run.source_unavailable"); }
}
Result<PlanView> parse_plan_view(std::string_view input) {
  auto parsed=parse_plan(input); if(!parsed) return parsed.error();
  return source_view(SourceInventory{std::move(parsed->value)});
}
Result<PlanView> source_view(const SourceInventory& inventory) {
  try {
    const auto& j=inventory.value;
    PlanView out;
    out.version_=j.value("version",4U);
    bool confirm_loose = inventory.payload_dir.value_or(false);
    if (!inventory.payload_dir.has_value() && out.version_ >= 6) {
      // V6 has no strategy. Preserve a low-confidence ask for custom profiles
      // while keeping the historical encoding behaviour of the two legacy IDs.
      const auto& id = j.at("profile").at("id");
      confirm_loose = id != "default" && id != "telegram";
    }
    if(out.version_>=2) {
      const auto& l=j.at("profile").at("limits");
      out.limits_=PlanLimits{*integer<std::uint64_t>(l,"max_entries"),*integer<std::uint64_t>(l,"max_unpacked_bytes"),
        *integer<std::uint64_t>(l,"max_seconds_per_container"),*integer<std::uint64_t>(l,"max_temp_bytes"),l.at("max_ratio").get<double>(),
        out.version_>=3?*integer<std::uint64_t>(l,"max_depth"):0};
    }
    out.mode_=j.at("mode")=="partial" ? ImportMode::partial : ImportMode::strict;
    const auto& scan = j.at("scan");
    out.scan_complete_ = scan.at("completeness") == "complete";
    // Archives share the max_entries label with the filesystem walk. V1 has no budget snapshot.
    const auto& hits = scan.at("limits_hit");
    out.filesystem_may_be_truncated_ =
        std::find(hits.begin(), hits.end(), "max_entries") != hits.end() &&
        (!out.limits_ || scan.at("counts").at("nodes").get<std::uint64_t>() >= out.limits_->max_entries);
    for(const auto& r:j.at("roots")) out.roots_.push_back({r.at("path").get<std::string>(),raw_bytes(r,"path_raw")});
    std::map<std::string,std::size_t> indices;
    for(const auto& n:j.at("nodes")) {
      PlanNode v;
      v.id=n.at("id"); v.path=n.at("path"); v.name=n.at("name"); v.root=n.at("root");
      const std::map<std::string,NodeKind> kinds{{"file",NodeKind::file},{"directory",NodeKind::directory},{"symlink",NodeKind::symlink},{"other",NodeKind::other}};
      v.kind=kinds.at(n.at("kind").get<std::string>()); v.available=n.at("status")=="available";
      v.empty=n.value("empty",false); v.excluded_only=n.value("excluded_only",false);
      v.detected=n.value("detected",std::string{}); v.size=integer<std::uint64_t>(n,"size"); v.mtime_ns=integer<std::int64_t>(n,"mtime_ns");
      if(n.contains("sha256")) v.sha256=n.at("sha256").get<std::string>();
      v.name_raw=raw_bytes(n,"name_raw"); v.path_raw=raw_bytes(n,"path_raw");
      if(n.contains("problem")) v.problem=read_problem(n.at("problem"));
      indices.emplace(v.id,out.nodes_.size()); out.nodes_.push_back(std::move(v));
    }
    std::map<std::string,std::size_t> archive_indices,entry_indices;
    if(out.version_>=2) {
      std::map<std::string,std::vector<std::size_t>> sets;
      if(out.version_>=4) for(const auto& c:j.at("candidates")) for(const auto& set:c.at("volume_sets")) {
        auto& members=sets[set.at("id").get<std::string>()];
        for(const auto& member:set.at("members")) members.push_back(indices.at(member.get<std::string>()));
      }
      std::map<std::string,std::size_t> record_positions;  // entry id -> position in archive_entries
      for(std::size_t i=0;i<j.at("archive_entries").size();++i) record_positions.emplace(j.at("archive_entries")[i].at("id").get<std::string>(),i);
      for(const auto& a:j.at("archives")) {
        PlanArchive v;
        std::string key;
        if(a.contains("node")) { key=a.at("node").get<std::string>(); v.node=indices.at(key); }
        else if(a.contains("volume_set")) {
          key=a.at("volume_set").get<std::string>();v.volume_set=key;v.node=sets.at(key).front();
          for(const auto& volume:a.at("volumes")) {
            PlanArchiveVolume item;item.index=volume.at("index");item.node=indices.at(volume.at("node").get<std::string>());
            item.size=*integer<std::uint64_t>(volume,"size");item.used=volume.at("used");
            if(volume.contains("first")) item.first=volume.at("first").get<bool>();
            if(volume.contains("last")) item.last=volume.at("last").get<bool>();
            v.volumes.push_back(std::move(item));
          }
        }
        else {
          // parse_plan guarantees that the parent archive precedes this one.
          key=a.at("entry").get<std::string>();
          v.parent_entry=record_positions.at(key);
          v.node=out.archives_.at(archive_indices.at(j.at("archive_entries")[*v.parent_entry].at("archive").get<std::string>())).node;
          v.depth=a.at("depth").get<std::uint64_t>();
          if(a.contains("sha256")) v.sha256=a.at("sha256").get<std::string>();
          v.temp=a.value("access",std::string{})=="temp";
        }
        v.status=a.at("status")=="listed" ? PlanArchiveStatus::listed : a.at("status")=="unreadable" ? PlanArchiveStatus::unreadable : PlanArchiveStatus::limit_exceeded;
        v.container=a.value("container",std::string{});v.solid=a.value("solid",false);
        if(a.contains("tail_bytes")) v.tail_bytes=*integer<std::uint64_t>(a,"tail_bytes");
        v.entry_count=a.at("entry_count"); v.comment_length=a.value("comment_length",std::uint64_t{0});
        v.encrypted_entries=a.at("encrypted_entries"); v.unsupported_entries=a.at("unsupported_entries"); v.zip64=a.value("zip64",false);
        v.name_encodings=a.at("name_encodings").get<std::vector<std::string>>();
        if(out.version_>=5 && a.contains("name_encoding")) {
          const auto& enc=a.at("name_encoding");v.encoding_basis=enc.at("basis");
          if(enc.contains("chosen"))v.encoding_chosen=enc.at("chosen").get<std::string>();
          v.encoding_unresolved=enc.at("decision")=="ask" && v.encoding_basis!="user";
        }
        if(a.contains("problem")) v.problem=read_problem(a.at("problem"));
        // Every descendant resolves to the same filesystem node, including a volume set's first member.
        if (v.status != PlanArchiveStatus::listed || inventory_limit(v.problem))
          out.nodes_.at(v.node).archive_inventory_incomplete = true;
        archive_indices.emplace(key,out.archives_.size());
        if(v.parent_entry) out.archive_by_entry_.emplace(*v.parent_entry,out.archives_.size());
        else if(v.volume_set) {
          out.archive_by_set_.emplace(*v.volume_set,out.archives_.size());
          for(const auto& volume:v.volumes) out.archive_by_node_.emplace(volume.node,out.archives_.size());
        } else out.archive_by_node_.emplace(v.node,out.archives_.size());
        out.archives_.push_back(std::move(v));
      }
      for(const auto& e:j.at("archive_entries")) {
        PlanArchiveEntry v; v.id=e.at("id"); v.path=e.at("path"); v.name_encoding=e.at("name_encoding");
        if(const auto raw=raw_bytes(e,"path_raw")) v.raw_path=raw->bytes;
        v.archive=archive_indices.at(e.at("archive").get<std::string>()); v.index=e.at("index");
        v.size=*integer<std::uint64_t>(e,"size");v.compressed_size_known=e.contains("compressed_size");
        if(v.compressed_size_known) v.compressed_size=*integer<std::uint64_t>(e,"compressed_size");
        v.crc32_known=e.contains("crc32");
        if(v.crc32_known) {const auto crc=e.at("crc32").get<std::string>();std::from_chars(crc.data(),crc.data()+crc.size(),v.crc32,16);}
        if(e.contains("method")) v.method=e.at("method");
        v.method_name=e.value("method_name",std::string{});v.encrypted=e.at("encrypted");v.available=e.at("status")=="available";
        v.encoding_exact=e.at("encoding_exact");
        const auto& owner=out.archives_.at(v.archive);
        if(owner.encoding_basis=="user" && v.name_encoding!="utf-8(bit11)" && v.name_encoding!="utf-8(0x7075)" &&
           !text::is_ascii({reinterpret_cast<const std::uint8_t*>(v.raw_path.data()),v.raw_path.size()})) {
          const auto cp=text::codepage_from_name(*owner.encoding_chosen);
          if(!cp || !text::decode_strict({reinterpret_cast<const std::uint8_t*>(v.raw_path.data()),v.raw_path.size()},*cp,v.path))
            throw detail::error("am.import.plan_invalid","/archives/"+std::to_string(v.archive)+"/name_encoding/chosen");
          v.name_encoding=*owner.encoding_chosen+"(user)";v.encoding_exact=false;
        }
        if(e.contains("encoding_confidence")) v.encoding_confidence=e.at("encoding_confidence").get<double>();
        const std::map<std::string,NodeKind> kinds{{"file",NodeKind::file},{"directory",NodeKind::directory},{"symlink",NodeKind::symlink},{"other",NodeKind::other}};
        v.kind=kinds.at(e.at("kind").get<std::string>()); v.detected=e.value("detected",std::string{});
        if(e.contains("problem")) v.problem=read_problem(e.at("problem"));
        if (inventory_limit(v.problem)) out.nodes_.at(owner.node).archive_inventory_incomplete = true;
        out.archives_[v.archive].entries.push_back(out.archive_entries_.size());
        entry_indices.emplace(v.id,out.archive_entries_.size()); out.archive_entries_.push_back(std::move(v));
      }
      for(auto& a:out.archives_) std::sort(a.entries.begin(),a.entries.end(),[&](auto x,auto y){return out.archive_entries_[x].index<out.archive_entries_[y].index;});
    }
    const auto skippable=skip_sources(j);
    for(const auto& c:j.at("candidates")) {
      PlanCandidate v;
      v.id=c.at("id"); v.root=c.at("root"); v.base_path=c.at("base_path"); v.title_hint=c.at("title_hint"); v.confidence=c.at("confidence");
      v.kind=c.at("kind")=="ready_asset" ? CandidateKind::ready_asset : CandidateKind::new_asset;
      const std::map<std::string,CandidateAction> actions{{"import",CandidateAction::import},{"skip",CandidateAction::skip},{"ask",CandidateAction::ask}};
      v.action=actions.at(c.at("action").get<std::string>());
      v.manual_skip_allowed=v.action==CandidateAction::skip && (out.version_>=6 || (out.version_>=4 && skip_without_matches(c,skippable)));
      v.reasons=c.at("reasons").get<std::vector<std::string>>(); v.warnings=c.at("warnings").get<std::vector<std::string>>();
      if(c.contains("asset_id")) v.asset_id=c.at("asset_id").get<std::string>();
      if(c.contains("revision")) v.revision=c.at("revision").get<std::uint64_t>();
      if(c.at("context").contains("sources")) for(const auto& s:c.at("context").at("sources")) v.sources.push_back({s.at("kind"),s.at("name")});
      std::map<std::string,std::size_t> volumes;
      for(const auto& s:c.at("volume_sets")) {
        PlanVolumeSet set; set.id=s.at("id"); set.scheme=s.at("scheme"); set.base=s.at("base"); set.confirmed=s.at("confirmed");
        set.missing_indices=s.at("missing_indices").get<std::vector<std::uint64_t>>();
        for(const auto& m:s.at("members")) set.members.push_back(indices.at(m.get<std::string>()));
        volumes.emplace(set.id,v.volume_sets.size()); v.volume_sets.push_back(std::move(set));
      }
      const std::map<std::string,InputKind> kinds{{"file",InputKind::file},{"directory",InputKind::directory},{"archive",InputKind::archive},{"multivolume_archive",InputKind::multivolume_archive}};
      for(const auto& in:c.at("inputs")) {
        PlanInput item; item.id=in.at("id"); item.kind=kinds.at(in.at("kind").get<std::string>());
        for(const auto& ref:in.at("objects")) {
          PlanObjectRef r;
          if(ref.contains("node")) r.node=indices.at(ref.at("node").get<std::string>());
          else r.volume_set=volumes.at(ref.at("volume_set").get<std::string>());
          item.objects.push_back(r);
        }
        v.inputs.push_back(std::move(item));
      }
      const std::map<std::string,EntryDecision> decisions{{"include",EntryDecision::include},{"exclude",EntryDecision::exclude},{"ask",EntryDecision::ask},{"skip",EntryDecision::skip},{"expand",EntryDecision::expand}};
      for(const auto& e:c.at("entries")) {
        PlanEntry entry{e.contains("node")?indices.at(e.at("node").get<std::string>()):std::size_t(-1),
          decisions.at(e.at("decision").get<std::string>()),e.value("rule_id",std::string{}),e.value("confidence",std::string{}),e.value("explanation_id",std::string{})};
        if(e.contains("archive_entry")) entry.archive_entry=entry_indices.at(e.at("archive_entry").get<std::string>());
        if(entry.archive_entry) {
          v.archive_decisions.emplace(*entry.archive_entry,v.entries.size());
          const auto& source=out.archive_entries_.at(*entry.archive_entry);
          if(entry.decision==EntryDecision::exclude && source.kind==NodeKind::directory) {
            auto prefix=source.path; if(!prefix.ends_with('/')) prefix+='/';
            v.excluded_archive_directories.emplace(std::make_pair(source.archive,std::move(prefix)),v.entries.size());
          }
        } else v.node_decisions.emplace(entry.node,v.entries.size());
        v.entries.push_back(std::move(entry));
      }
      for(const auto& d:c.at("directories")) v.directories.push_back(indices.at(d.get<std::string>()));
      for(const auto& l:c.at("suggested_links")) v.suggested_links.push_back({l.at("url"),indices.at(l.at("node").get<std::string>()),l.at("ad")});
      if(out.version_ < 6) for(const auto& m:c.at("matches")) {
        PlanMatch match; match.kind=m.at("kind"); match.asset_id=m.at("asset_id"); match.object_id=m.value("object_id",std::string{}); match.relation=m.value("relation",std::string{});
        if(m.contains("node")) match.node=indices.at(m.at("node").get<std::string>());
        v.matches.push_back(std::move(match));
      }
      const bool boundary_ask = confirm_loose && v.confidence == "low";
      if(!boundary_ask && out.version_>=5 && (out.version_<6 || c.at("matches").empty()) && v.action==CandidateAction::ask &&
         std::find(v.reasons.begin(),v.reasons.end(),"name_encoding_ambiguous")!=v.reasons.end() &&
         v.warnings.empty()) {
        const auto active=detail::active_archives(out,v);
        bool unresolved=std::any_of(active.begin(),active.end(),[&](auto ai){return out.archives_[ai].encoding_unresolved;});
        for(const auto& e:v.entries) {
          if(e.archive_entry && !active.contains(out.archive_entries_.at(*e.archive_entry).archive)) continue;
          if((e.archive_entry?archive_entry_decision(out,v,*e.archive_entry):e).decision==EntryDecision::ask)
            unresolved=true;
        }
        if(!unresolved)v.action=CandidateAction::import;
      }
      out.candidates_.push_back(std::move(v));
    }
    return out;
  } catch(const Error& e) { return e; }
  catch(const std::exception& e) { return detail::error("am.import.plan_invalid",e.what()); }
  catch(...) { return detail::error("am.import.plan_invalid"); }
}
} // namespace am::import
