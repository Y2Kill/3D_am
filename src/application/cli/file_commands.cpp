#include "file_commands.hpp"

#include <CLI/CLI.hpp>
#include <charconv>
#include <cstddef>
#include <filesystem>
#include <iostream>
#include <memory>
#include <string>
#include <system_error>
#include <utility>
#include <vector>
#include "am/application/job_service.hpp"
#include "am/services/asset_files/service.hpp"
#include "am/services/axis_jobs.hpp"

namespace {
namespace app = am::application;
namespace files = am::asset_files;
namespace axis = am::model_axis;
using files::Json;
struct Arguments {
  files::Request request;
  std::string library;
  std::vector<std::string> paths, categories, branches;
  bool enqueue = false;
};
template<class T> T take(am::Result<T> r) {
  if (!r) throw r.error();
  return std::move(r).value();
}
std::filesystem::path path(const std::string& s) {
  return std::filesystem::path(std::u8string(s.begin(),s.end()));
}
Json execute(Arguments& args, bool verbose, std::stop_token stop) {
  auto& r = args.request;
  auto result = files::outcome(r.action,"failed",4);
  try {
    const auto root = path(args.library);
    if (r.action == "list") {
      am::library::OpenOptions options;
      options.mode = am::library::Mode::read_only;
      auto catalog = take(am::catalog::Catalog::open(root,options));
      return take(files::list(catalog,r.asset_id));
    }
    for (const auto& s : args.paths) r.paths.push_back(path(s));
    for (const auto& s : args.categories) r.categories.push_back({s});
    for (const auto& s : args.branches)
      r.categories.push_back(Json::parse(s).get<std::vector<std::string>>());
    if ((r.action == "remove" || r.action == "replace") && !r.yes)
      throw am::Error::make(am::Errc::invalid_argument,"Confirmation required","--yes").id("am.files.invalid");
    app::JobServiceOptions options;
    options.poll_backup_schedule = false;
    if (verbose) options.on_event = [](const auto& event) {
      if (event.kind == am::jobs::EventKind::progress)
        std::cerr << event.job.progress.stage << " " << event.job.progress.done.value_or(0) << " bytes\n";
    };
    auto owner = take(app::JobService::open(root,options));
    const auto library = owner.catalog().library().config().library_id;
    result["library_id"] = library;
    const auto spec = take(files::prepare(owner.catalog(),r));
    const auto asset = Json::parse(spec.params_json).at("asset_id").get<std::string>();
    const auto job = take(owner.enqueue(spec));
    result = files::outcome(r.action,"queued",0,library,asset,job.job_id);
    if (args.enqueue) return result;
    take(owner.run(stop,am::jobs::RunMode::keep_session,job.job_id));
    const auto final = take(owner.store().get(job.job_id));
    if (final && final->result_json) {
      auto data = Json::parse(*final->result_json);
      if (data.contains("outcome")) return data;
    }
    if (final && final->error_json) {
      const auto err = Json::parse(*final->error_json);
      auto failure = files::failure(result,am::Error::make(am::Errc::incomplete,"Job stopped")
          .id(err.value("message_id","am.files.uncertain")));
      failure["exit_code"] = 3;
      failure["outcome"] = "attention";
      return failure;
    }
    return files::outcome(r.action,stop.stop_requested() ? "interrupted" : "attention",3,library,asset,job.job_id);
  } catch (const am::Error& error) {
    return files::failure(result,error);
  } catch (const Json::exception&) {
    return files::failure(result,am::Error::make(am::Errc::invalid_argument,"Invalid category","--category-json")
                                     .id("am.files.invalid"));
  }
}
struct AxisArgs {
  axis::Request request;
  std::string library;
  bool list = false, enqueue = false;
};
Json execute_axis(const AxisArgs& args, std::stop_token stop) {
  const auto& r = args.request;
  auto result = axis::outcome(r);
  if (args.list) result["action"] = "list";
  try {
    if (args.list) {
      am::library::OpenOptions options;
      options.mode = am::library::Mode::read_only;
      auto catalog = take(am::catalog::Catalog::open(path(args.library),options));
      result["library_id"] = catalog.library().config().library_id;
      return take(axis::list(catalog,r.asset_id));
    }
    app::JobServiceOptions options;
    options.poll_backup_schedule = false;
    auto owner = take(app::JobService::open(path(args.library),options));
    result["library_id"] = owner.catalog().library().config().library_id;
    const auto job = take(owner.enqueue(take(axis::prepare(owner.catalog(),r))));
    result["job_id"] = job.job_id;
    if (args.enqueue) return result;
    take(owner.run(stop,am::jobs::RunMode::keep_session,job.job_id));
    const auto final = take(owner.store().get(job.job_id));
    if (final && final->result_json) {
      auto data = Json::parse(*final->result_json);
      if (data.contains("outcome")) return data;
    }
    result["outcome"] = stop.stop_requested() ? "interrupted" : "attention";
    result["exit_code"] = 3;
    return result;
  } catch (const am::Error& error) {
    return axis::failure(result,error);
  }
}
std::string field(const Json& j, const char* key) { return j.at(key).get<std::string>(); }
// Source positions are one-based. Only the invocation knows the original paths.
bool show_file_context(const Json& result, const Arguments& args) {
  const auto& err = result.at("error");
  const auto id = field(err,"message_id");
  auto show = [&](std::size_t position) {
    if (!position || position > args.paths.size()) return false;
    const auto name = path(args.paths[position - 1]).filename().u8string();
    if (name.empty()) return false;
    std::cerr << " File " << position << " of " << args.paths.size() << " ("
              << std::string(name.begin(), name.end()) << ").";
    return true;
  };
  if (id == "am.files.source") {
    const auto detail = field(err,"detail");
    std::size_t position = 0;
    const auto end = detail.data() + detail.size();
    const auto parsed = std::from_chars(detail.data(), end, position);
    return parsed.ec == std::errc{} && parsed.ptr == end && show(position);
  }
  if (id == "am.files.duplicate_names" && result.contains("conflicts")) {
    bool shown = false;
    for (const auto& item : result.at("conflicts"))
      shown |= show(item.at("position").get<std::size_t>());
    return shown;
  }
  return id == "am.files.incompatible" && args.request.action == "replace" && args.paths.size() == 1 && show(1);
}
void present(const Json& result, const Arguments& args, bool json, bool verbose, int& code) {
  code = result.value("exit_code",0);
  if (json) std::cout << result << '\n';
  if (result.at("format") == "am-asset-files") {
    if (!json) for (const auto& f : result.at("files"))
      std::cout << field(f,"file_id") << '\t' << field(f,"size_bytes") << '\t' << field(f,"path") << '\n';
    return;
  }
  if (!result.at("error").is_null()) {
    const auto& err = result.at("error");
    const auto id = field(err,"message_id");
    std::cerr << app::message_text(id);
    if (verbose) std::cerr << " [" << id << "]";
    if ((json || !show_file_context(result, args)) && !field(err,"detail").empty())
      std::cerr << " " << field(err,"detail");
    std::cerr << '\n';
  } else if (!json) {
    std::cout << field(result,"outcome") << " " << field(result,"asset_id") << " " << field(result,"job_id") << '\n';
    if (result.contains("files")) for (const auto& f : result.at("files"))
      std::cout << field(f,"status") << " " << field(f,"file_id") << " " << field(f,"name") << '\n';
  }
  for (const auto& w : result.at("warnings")) std::cerr << app::message_text(w.get<std::string>()) << '\n';
}
}  // namespace

void add_axis_commands(CLI::App& cli, bool& json, bool& verbose, int& code,
                       std::function<void(std::function<void(std::stop_token)>)> signals) {
  auto* model = cli.add_subcommand("model","Model display settings")->require_subcommand(1);
  auto* group = model->add_subcommand("up-axis","Saved model orientation")->require_subcommand(1);
  for (bool list : {true,false}) {
    auto args = std::make_shared<AxisArgs>();
    args->list = list;
    auto& r = args->request;
    auto* command = group->add_subcommand(list ? "list" : "set");
    command->add_option("library",args->library)->required();
    command->add_option("asset-id",r.asset_id)->required();
    if (!list) {
      command->add_option("code",r.axis,"z, y, x, neg_z, neg_y or neg_x")->required();
      command->add_option("--file",r.file_ids,"STL, PLY, OBJ or 3MF FileID, repeatable")->expected(1)->allow_extra_args(false)->take_all();
      command->add_flag("--all",r.all,"All STL, PLY, OBJ and 3MF models")->disable_flag_override();
      command->add_flag("--yes",r.yes,"Replace different saved orientations with --all")->disable_flag_override();
      command->add_option("--expected-rev",r.expected_rev)->required();
      command->add_option("--expected-manifest-sha256",r.expected_manifest_sha256);
      command->add_flag("--enqueue-only",args->enqueue,"Queue without running");
    }
    command->add_flag("--json",json,"Print one UTF-8 JSON object");
    command->add_flag("--verbose",verbose,"Include diagnostic IDs");
    command->callback([args,signals,&json,&verbose,&code] {
      signals([&](std::stop_token stop) {
        const auto result = execute_axis(*args,stop);
        code = result.value("exit_code",0);
        if (json) std::cout << result << '\n';
        else if (!result.contains("outcome")) {
          std::cout << "Revision " << result.at("revision") << " " << field(result,"manifest_sha256") << '\n';
          for (const auto& f : result.at("models"))
            std::cout << field(f,"file_id") << '\t' << field(f,"effective_axis") << '\t'
                      << (f.at("saved_axis").is_null() ? "-" : field(f,"saved_axis")) << '\t' << field(f,"path") << '\n';
        } else if (!result.at("job_id").is_null())
          std::cout << field(result,"outcome") << ' ' << field(result,"job_id") << '\n';
        if (result.contains("error") && !result.at("error").is_null()) {
          const auto& e = result.at("error");
          const auto id = field(e,"message_id");
          std::cerr << app::message_text(id);
          if (id == "am.model.axis_replace") std::cerr << ' ' << field(e,"detail");
          if (verbose) std::cerr << " [" << id << "]";
          std::cerr << '\n';
        }
        for (const auto& w : result.at("warnings")) std::cerr << app::message_text(w.get<std::string>()) << '\n';
      });
    });
  }
}

void add_file_commands(CLI::App& library, bool& json, bool& verbose, int& code,
                       std::function<void(std::function<void(std::stop_token)>)> signals) {
  auto* group = library.add_subcommand("files","List or change the files of one asset");
  group->require_subcommand(1);
  for (const std::string action : {"create","list","add","replace","remove"}) {
    auto args = std::make_shared<Arguments>();
    auto& r = args->request;
    r.action = action;
    const bool create = action == "create", add = action == "add", list = action == "list";
    auto* command = create ? library.add_subcommand("create-asset","Create an asset with an optional set of files")
                           : group->add_subcommand(action);
    command->add_option("library",args->library)->required();
    if (!create) command->add_option("asset-id",r.asset_id)->required();
    if (create) {
      command->add_option("--title",r.title,"Asset title");
      auto repeat = [&](const char* option, auto& values, const char* help) {
        command->add_option(option,values,help)->expected(1)->allow_extra_args(false)->take_all();
      };
      repeat("--tag",r.tags,"Tag, repeatable");
      repeat("--category",args->categories,"One literal category segment, repeatable");
      repeat("--category-json",args->branches,"JSON array of category segments, repeatable");
    }
    if (add) command->add_option("--cover",r.cover.file_id,"Keep an existing image as the cover");
    if (create || add) {
      command->add_flag("--keep-duplicates",r.keep_duplicates,"Include files with identical content");
      command->add_option("files",args->paths,"Regular files");
    } else if (!list) {
      command->add_option("file-id",r.target.file_id)->required();
      if (action == "replace") command->add_option("file",args->paths)->expected(1)->required();
      command->add_flag("--yes",r.yes,"Confirm loss of the previous content")->disable_flag_override();
    }
    if (!list) command->add_flag("--enqueue-only",args->enqueue,"Queue without running");
    command->add_flag("--json",json,"Print one UTF-8 JSON object");
    command->add_flag("--verbose",verbose,"Include progress and diagnostic IDs");
    command->callback([args,signals,&json,&verbose,&code] {
      signals([&](std::stop_token stop){ present(execute(*args,verbose,stop),*args,json,verbose,code); });
    });
  }
}
