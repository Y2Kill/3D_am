#include "metadata_commands.hpp"

#include <CLI/CLI.hpp>
#include <fstream>
#include <iostream>
#include <map>
#include <memory>

#include "am/application/asset_service.hpp"
#include "am/application/metadata_service.hpp"
#include "am/foundation/json_text.hpp"

namespace {
namespace app = am::application;
using am::metadata::Json;
using am::metadata::Request;

struct Arguments {
  CLI::App& command;
  Request request;
  std::string library, value_json, sha;
  std::map<std::string, std::string> strings;
  std::map<std::string, CLI::Option*> string_options;
  std::vector<std::string> segments, assets, tags;
  std::uint64_t revision = 0;
  int position = 0;
  bool clear_color = false, yes = false, by_key = false;
  CLI::Option *json_option = nullptr, *position_option = nullptr, *revision_option = nullptr;
  bool category_path = false;

  Arguments(CLI::App& parent, const std::string& action, const char* description)
      : command(*parent.add_subcommand(action, description)) {
    request.group = parent.get_name();
    request.action = action;
    command.add_option("library", library, "Library directory")->required();
  }
  void id(const char* label, bool required = true) {
    auto* option = command.add_option(label, request.id);
    if (required) option->required();
  }
  CLI::Option* string(const char* option, const char* key, bool required = true) {
    auto* field = command.add_option(option, strings[key]);
    string_options[key] = field;
    if (required) field->required();
    return field;
  }
  void value(bool required = true) {
    json_option = command.add_option("--value-json", value_json, "Value as a JSON literal");
    if (required) json_option->required();
  }
  void path() {
    value(false);
    category_path = true;
    command.add_option("--segment", segments, "Category path segment; repeat from root to leaf")
        ->expected(1)
        ->take_all()
        ->excludes(json_option);
  }
  void at_position(bool required) {
    position_option = command.add_option("--position", position, "Zero-based position")->check(CLI::NonNegativeNumber);
    if (required) position_option->required();
  }
  void confirm() { command.add_flag("--yes", yes, "Confirm this change")->required()->disable_flag_override(); }
  void asset() {
    id("asset-id");
    if (request.group != "source")
      command.add_flag("--drop-claims", request.drop_supporting_claims)->disable_flag_override();
    revision_option = command.add_option("--expected-rev", revision, "Base asset revision")->check(CLI::PositiveNumber);
    command.add_option("--expected-manifest-sha256", sha, "SHA-256 of the base manifest")
        ->needs(revision_option)
        ->check(CLI::Validator(
            [](std::string& s) -> std::string {
              return s.size() == 64 && s.find_first_not_of("0123456789abcdef") == std::string::npos
                         ? ""
                         : "Expected 64 lowercase hexadecimal digits";
            },
            "SHA-256"));
  }
  am::Result<Request> input() {
    auto result = request;
    for (const auto& [key, option] : string_options)
      if (option->count()) result.args[key] = strings.at(key);
    if (!assets.empty()) result.args["assets"] = assets;
    if (!tags.empty()) result.args["tags"] = tags;
    if (result.args.contains("branch_to")) {
      const auto& raw = strings.at("branch_to");
      if (!am::json::parse_strict(raw))
        return am::Error::make(am::Errc::invalid_argument, "Invalid path").id("am.metadata.invalid_argument");
      result.args["branch_to"] = Json::parse(raw, nullptr, false);
    }
    if (clear_color) result.args["color"] = nullptr;
    if (by_key) result.args["by_key"] = true;
    if (position_option && position_option->count()) result.args["position"] = position;
    if (revision_option && revision_option->count()) result.expected_rev = revision;
    if (!sha.empty()) result.expected_manifest_sha256 = sha;
    const auto value_key = request.action.starts_with("tree-") ? "path" : "value";
    if (json_option && json_option->count()) {
      auto checked = am::json::parse_strict(value_json);
      if (!checked)
        return am::Error::make(am::Errc::invalid_argument, "Invalid or ambiguous JSON value",
                               checked.error().message_id)
            .id("am.metadata.invalid_argument");
      auto parsed = Json::parse(value_json, nullptr, false);
      if (parsed.is_discarded())
        return am::Error::make(am::Errc::invalid_argument, "Invalid JSON value").id("am.metadata.invalid_argument");
      result.args[value_key] = std::move(parsed);
    } else if (category_path) {
      if (segments.empty())
        return am::Error::make(am::Errc::invalid_argument, "Provide --segment or --value-json")
            .id("am.metadata.invalid_argument");
      result.args[value_key] = segments;
    }
    return result;
  }
};

void batch(const std::string& root, Json input, const std::string& file, bool json, int& code, std::stop_token stop) {
  auto invalid = [&] {
    code = 2;
    if (json) std::cout << Json{{"error", {{"message_id", "am.metadata.invalid_argument"}}}} << '\n';
    std::cerr << app::message_text("am.metadata.invalid_argument") << '\n';
  };
  if (!file.empty()) {
    std::ifstream in(std::filesystem::path(std::u8string(file.begin(), file.end())), std::ios::binary);
    std::string line;
    input["ids"] = Json::array();
    while (std::getline(in, line)) {
      if (!line.empty() && line.back() == '\r') line.pop_back();
      input["ids"].push_back(line);
    }
    if (!in.eof() || in.bad() || input["ids"].empty()) return invalid();
  }
  auto result =
      app::bulk_metadata(std::filesystem::path(std::u8string(root.begin(), root.end())), std::move(input), stop);
  if (!result) {
    auto& e = result.error();
    code = e.code == am::Errc::invalid_argument ? 2 : static_cast<int>(app::error_exit_code(e));
    if (json) std::cout << Json{{"error", {{"message_id", e.message_id}}}} << '\n';
    std::cerr << app::message_text(e) << '\n';
    return;
  }
  if (result->is_object()) {
    if (json)
      std::cout << *result << '\n';
    else
      for (const auto& s : result->at("items"))
        std::cout << s.at("id") << " " << s.at("state") << " " << s.at("target") << " " << s.at("value") << '\n';
    return;
  }
  for (const auto& r : *result) {
    if (json)
      std::cout << r << '\n';
    else if (r.at("format") == "am-metadata-bulk-plan") {
      if (r.at("type") == "summary")
        std::cout << r.at("change") << " of " << r.at("count") << " will change, " << r.at("no_op")
                  << " unchanged, " << r.at("skipped") << " skipped, " << r.at("error") << " errors\n";
      else
        std::cout << r.value("asset_id", "") << " " << r.value("outcome", "") << " " << r.at("fields")
                  << " " << r.value("message_id", "") << '\n';
    } else
      std::cout << r.value("asset_id", r.at("job_id").get<std::string>()) << " " << r.at("outcome").get<std::string>()
                << " " << r.value("message_id", "") << '\n';
  }
  const auto& summary = result->back();
  code = summary.contains("exit_code") ? summary.at("exit_code").get<int>() :
         (summary.at("skipped") != 0 || summary.at("error") != 0 ? 3 : 0);
}
struct Selection {
  std::string file, query;
  bool all = false, enqueue = false, dry_run = false;
  std::vector<std::int64_t> suggestions;
};
void run(Arguments& args, bool json, bool verbose, int& code) {
  auto input = args.input();
  Json current;
  const std::filesystem::path root(std::u8string(args.library.begin(), args.library.end()));
  auto result = input ? app::edit_metadata(root, *input, &current) : am::Result<Json>(input.error());
  if (!result) {
    const auto& error = result.error();
    code = input ? static_cast<int>(app::error_exit_code(error)) : static_cast<int>(app::ExitCode::usage);
    if (json) {
      auto details = app::error_json(error);
      Json out{{"command", args.request.group + " " + args.request.action},
               {"error", details ? *details : Json{{"message_id", error.message_id}}}};
      if (!current.is_null()) out["current"] = current;
      std::cout << out << '\n';
    }
    std::cerr << app::message_text(error) << '\n';
    if ((verbose || error.message_id == "am.metadata.alias_conflict" ||
         error.message_id == "am.metadata.source_referenced") && !error.ctx.detail.empty())
      std::cerr << error.ctx.detail << '\n';
    if (!json && !current.is_null()) std::cerr << "Current asset state: " << current << '\n';
    return;
  }
  if (result->contains("sources")) {
    if (json) std::cout << *result << '\n';
    else for (const auto& row : result->at("sources")) std::cout << row << '\n';
    return;
  }
  if (json) {
    std::cout << *result << '\n';
  } else if (result->contains("items")) {
    for (const auto& item : result->at("items")) std::cout << item << '\n';
  } else {
    const auto& object = result->at("object");
    std::cout << (result->at("no_op") == true ? "Unchanged " : "Updated ") << object.at("kind").get<std::string>()
              << ' ' << object.at("id").get<std::string>();
    if (result->contains("revision")) std::cout << " (revision " << result->at("revision") << ')';
    std::cout << '\n';
  }
  for (const auto& warning : result->at("warnings")) {
    const auto& id = warning.at("message_id").get_ref<const std::string&>();
    if (!json) {
      if (id == "metadata.tag_keys_merged") std::cerr << warning.at("args").at("count") << " ";
      std::cerr << app::message_text(id) << '\n';
      if (id == "metadata.alias_conflicts_remaining")
        std::cerr << warning.at("args").at("detail").get_ref<const std::string&>() << '\n';
    }
    if (id == "metadata.validation_partial" || id == "metadata.op_log_failed" ||
        id == "metadata.definition_registration_failed" || id == "am.catalog.index_update_failed")
      code = static_cast<int>(app::ExitCode::partial);
  }
}
}  // namespace

void bulk_lifecycle(const std::string& root, const std::string& action, const std::vector<std::string>& ids,
                    const std::string& file, bool enqueue, bool yes, bool all, bool json, int& code,
                    std::stop_token stop) {
  if ((!file.empty() && (!ids.empty() || all)) || (file.empty() && ids.empty() && !all)) {
    code = 2;
    std::cerr << "Select assets once.\n";
    return;
  }
  batch(root, Json{{"action", action}, {"ids", ids}, {"yes", yes}, {"all", all}, {"enqueue", enqueue}}, file, json,
        code, stop);
}
void add_metadata_commands(CLI::App& cli, bool& json, bool& verbose, int& exit_code,
                           std::function<void(std::function<void(std::stop_token)>)> signals) {
  auto group = [&](const char* name, const char* description) {
    auto* parent = cli.add_subcommand(name, description);
    parent->require_subcommand(1);
    return parent;
  };
  auto sub = [&](CLI::App* parent, const char* action, const char* description) {
    auto args = std::make_shared<Arguments>(*parent, action, description);
    args->command.add_flag("--json", json, "Print one UTF-8 JSON object");
    args->command.add_flag("--verbose", verbose, "Include technical details");
    args->command.callback([args, &json, &verbose, &exit_code] { run(*args, json, verbose, exit_code); });
    return args;
  };

  auto* source = group("source", "Read and edit asset sources");
  sub(source, "list", "List sources in manifest order")->id("asset-id");
  for (auto action : {"add", "set", "confirm", "remove"}) {
    auto args = sub(source, action, "Edit one asset source");
    args->asset();
    const bool add = args->request.action == "add";
    if (!add) args->string("source-id", "source_id");
    if (add || args->request.action == "set") {
      args->string("--kind", "kind", add);
      args->string("--name", "name", false);
      args->string("--url", "url", false);
    }
  }
  auto* tag = group("tag", "Edit asset tags and the library tag dictionary");
  auto* category = group("category", "Edit asset category paths and the library category tree");
  for (auto* parent : {tag, category}) {
    for (auto action : {"add", "remove"}) {
      auto args = sub(parent, action, "Add or remove one asset assignment");
      args->asset();
      if (parent == tag)
        args->string("tag", "value");
      else
        args->path();
    }
    auto replace = sub(parent, "replace", "Replace the ordered list");
    replace->asset();
    replace->value();
    replace->confirm();
  }
  auto rename = sub(tag, "rename", "Rename a tag on one asset");
  rename->asset();
  rename->string("old-tag", "value");
  rename->string("new-tag", "to");
  auto dict = sub(tag, "dict-set", "Set a tag's display name or color");
  dict->id("tag");
  dict->string("--display", "display", false);
  auto* color = dict->string("--color", "color", false);
  dict->command.add_flag("--clear-color", dict->clear_color)->excludes(color);
  sub(tag, "dict-list", "List dictionary entries");
  sub(tag, "dict-remove", "Remove a dictionary entry and its links")->id("tag");
  auto merge = sub(tag, "merge", "Link other tags as synonyms of the main tag");
  merge->id("main-tag");
  merge->command.add_option("other-tags", merge->tags)->required();
  for (auto action : {"alias-add", "alias-remove"}) {
    auto args = sub(tag, action, "Change an alias of a dictionary tag");
    args->id("canonical-tag");
    args->string("alias", "alias");
  }
  auto tree = sub(category, "tree-set", "Set the display name or position of a category");
  tree->path();
  tree->string("--display", "display", false);
  tree->at_position(false);
  sub(category, "tree-list", "List library category paths");
  sub(category, "tree-remove", "Remove a path from the library tree")->path();

  auto* meta = group("meta", "Edit standard metadata fields on an asset");
  auto* cover = meta->add_subcommand("cover", "Choose the asset cover");
  cover->require_subcommand(1);
  auto choose = sub(cover, "set", "Use an image in this asset as its cover");
  choose->asset();
  choose->string("file-id", "value");
  auto* bulk = meta->add_subcommand("bulk", "Queue an edit of a frozen asset selection");
  bulk->require_subcommand(1);
  auto* suggestions = group("suggestion", "Review metadata suggestions");
  auto add_batch = [&](CLI::App* parent, std::string name, bool single) {
    auto args = sub(parent, name.c_str(), "Review suggestions or edit a selection");
    auto s = std::make_shared<Selection>();
    auto action = single ? "suggestion." + name : name;
    auto& cmd = args->command;
    if (!single) cmd.get_option("--json")->description("Print UTF-8 JSON Lines");
    if (single)
      args->id("asset-id");
    else {
      auto set = cmd.add_option_group("Selection");
      set->add_option("--ids-from", s->file)->check(CLI::ExistingFile);
      set->add_option("--query", s->query);
      set->require_option(1);
      auto* enqueue = cmd.add_flag("--enqueue", s->enqueue);
      cmd.add_flag("--dry-run", s->dry_run, "Plan changes without writing or queuing")->excludes(enqueue);
    }
    if (action.starts_with("suggestion.") && action != "suggestion.list") {
      auto set = cmd.add_option_group("Suggestions");
      set->add_option("--id", s->suggestions)->expected(1)->take_all()->check(CLI::PositiveNumber);
      set->add_flag("--all", s->all);
      set->require_option(1);
    }
    if (action.starts_with("tag."))
      cmd.add_flag("--by-key", args->by_key, "Match tag spelling variants")->disable_flag_override();
    if (action == "tag.replace") args->string("--to", "to", false);
    if (action == "category.replace") args->string("--branch-to-json", "branch_to", false);
    if (action == "tag.add" || action == "tag.remove") args->string("tag", "value");
    if (action == "category.add" || action == "category.remove") args->path();
    if (action.starts_with("field.") || action.starts_with("meta.")) args->string("field", "field");
    if (action == "field.set") args->string("--unit", "unit", false);
    if (action == "meta.set") {
      args->value(false);
      auto* add = args->string("--add-json", "add", false)->excludes(args->json_option);
      auto* remove = args->string("--remove-json", "remove", false)->excludes(args->json_option)->excludes(add);
      args->string("--confirm-json", "confirm", false)->excludes(args->json_option)->excludes(add)->excludes(remove);
    } else if (action.ends_with(".replace") || action.ends_with(".set")) args->value();
    if (action.ends_with(".replace") || action.ends_with(".clear")) args->confirm();
    if (action == "suggestion.confirm" || action.starts_with("meta.") || action == "field.set" ||
        action == "field.clear")
      cmd.add_flag("--drop-claims", args->request.drop_supporting_claims)->disable_flag_override();
    cmd.callback([args, s, action, single, signals, &json, &exit_code] {
      auto req = args->input();
      if (req && action == "meta.set" && !req->args.contains("value")) {
        const auto key = req->args.contains("add") ? "add" : req->args.contains("confirm") ? "confirm" : "remove";
        auto raw = req->args.value(key, "");
        if (!am::json::parse_strict(raw)) {
          exit_code = 2;
          if (json) std::cout << Json{{"error", {{"message_id", "am.metadata.invalid_argument"}}}} << '\n';
          return;
        }
        req->args[key] = Json::parse(raw);
      }
      if (!req || (!single && s->file.empty() && !am::json::parse_strict(s->query))) {
        exit_code = 2;
        if (json) std::cout << Json{{"error", {{"message_id", "am.metadata.invalid_argument"}}}} << '\n';
        std::cerr << app::message_text("am.metadata.invalid_argument") << '\n';
        return;
      }
      Json input = {{"action", action},
                    {"args", req->args},
                    {"yes", args->yes},
                    {"enqueue", s->enqueue},
                    {"dry_run", s->dry_run},
                    {"all", s->all},
                    {"suggestion_ids", s->suggestions},
                    {"drop_supporting_claims", req->drop_supporting_claims}};
      if (single) input["ids"] = Json::array({req->id});
      if (!s->query.empty()) input["query"] = Json::parse(s->query, nullptr, false);
      signals([&](std::stop_token stop) { batch(args->library, input, s->file, json, exit_code, stop); });
    });
  };
  for (auto a : {"tag.add", "tag.remove", "tag.replace", "category.add", "category.remove", "category.replace",
                 "meta.set", "meta.clear", "field.set", "field.clear", "field.propagate", "suggestion.confirm",
                 "suggestion.reject", "suggestion.dismiss"})
    add_batch(bulk, a, false);
  for (auto a : {"list", "confirm", "dismiss", "reject"}) add_batch(suggestions, a, true);
  auto* field = group("field", "Edit custom field values and library definitions");
  for (auto* parent : {meta, field}) {
    auto set = sub(parent, "set", "Set an asset field value");
    set->asset();
    set->string("field", "field");
    set->value();
    if (parent == field) set->string("--unit", "unit", false);
    auto clear = sub(parent, "clear", "Clear an asset field value");
    clear->asset();
    clear->string("field", "field");
    clear->confirm();
  }
  sub(field, "define", "Create a library field definition")->value();
  auto update = sub(field, "update", "Update a library field definition");
  update->id("field-id");
  update->value();
  sub(field, "list", "List library field definitions");
  sub(field, "undefine", "Remove a library field definition")->id("field-id");

  auto* collection = group("collection", "Manage collections and their membership");
  auto create = sub(collection, "add", "Create a collection");
  create->string("name", "name");
  create->string("--parent", "parent", false);
  sub(collection, "list", "List collections or the members of one collection")->id("collection-id", false);
  auto name = sub(collection, "rename", "Rename a collection");
  name->id("collection-id");
  name->string("name", "name");
  sub(collection, "remove", "Remove a collection and its descendants")->id("collection-id");
  auto move = sub(collection, "move", "Move a collection to a new parent or the root");
  move->id("collection-id");
  move->string("--parent", "parent", false);
  move->at_position(false);
  auto order = sub(collection, "order", "Change a collection's position among its siblings");
  order->id("collection-id");
  order->at_position(true);
  sub(collection, "clear", "Remove all members from a collection")->id("collection-id");
  for (auto action : {"add-assets", "remove-assets", "order-assets"}) {
    auto args = sub(collection, action, "Update membership or supply the complete member order");
    args->id("collection-id");
    args->command.add_option("asset-ids", args->assets)->required();
  }
  auto* searches = group("saved-search", "Manage saved catalog searches");
  auto add_search = sub(searches, "add", "Save a named query");
  add_search->string("name", "name");
  add_search->value();
  sub(searches, "list", "List saved searches");
  auto rename_search = sub(searches, "rename", "Rename a saved search");
  rename_search->id("search-id");
  rename_search->string("name", "name");
  auto set_search = sub(searches, "set", "Replace a saved query");
  set_search->id("search-id");
  set_search->value();
  sub(searches, "remove", "Remove a saved search")->id("search-id");
}
