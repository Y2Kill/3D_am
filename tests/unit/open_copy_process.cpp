#include "fault_world.hpp"
#include "am/application/open_copy.hpp"
#include "am/application/job_service.hpp"
#include <algorithm>
#include "am/application/user_config.hpp"
#include <cstdlib>
#include <iostream>

namespace cp = am::application::copies;
using namespace fault_test;

// Test editor and a fresh process on each side of an abrupt exit.
int main(int argc, char** argv) try {
  if (argc != 5 || std::string_view(argv[1]) != "--config-dir") return 2;
  auto config = fs::absolute(argv[2]);
  auto work = config.parent_path();
  auto root = work / "library";
  auto state = take(am::application::default_state_dir({},config));
  cp::Options options{state};
  options.quiet = std::chrono::milliseconds(2);
  std::string action = argv[3], cut = argv[4];
  options.point = [&](std::string_view step) { if (step == cut) std::_Exit(73); };
  if (action == "issue") {
    write(work / "part.stl","base");
    take(am::library::Library::init(root));
    auto cat = take(am::catalog::Catalog::open(root,writable()));
    auto ref = take(cat.create(request(work / "part.stl"))).change.ref;
    auto snap = take(cat.library().assets().snapshot(ref));
    auto& f = snap.manifest().known().at("files").front();
    take(cp::open(options,cat.library(),ref,{f.at("id").get<std::string>(),f.at("sha256").get<std::string>()},"test"));
    return 0;
  }
  if (action == "cleanup") {
    options.retention = std::chrono::seconds(0);
    return take(cp::cleanup(options)) == 0 ? 0 : 5;
  }
  auto all = take(cp::list(options));
  if (all.size() != 1 || all.front().issue) return 3;
  auto& copy = all.front();
  auto main = copy.directory / "part.stl";
  if (action == "recover") {
    auto result = cp::recover(options,copy.id);
    return result && result->phase == "ready" ? 0 : 4;
  }
  if (action == "edit") {
    write(main,"edit");
    std::_Exit(73);
  }
  if (action == "rename") {
    write(copy.directory / "saving.tmp","next");
    fs::rename(copy.directory / "saving.tmp",main);
    return 0;
  }
  if (action == "save_as") {
    write(copy.directory / "new.stl","side");
    return 0;
  }
  if (action == "check") {
    auto edit = take(cp::inspect(options,copy.id,cp::Scan::full));
    return std::count_if(edit.files.begin(),edit.files.end(),[](const auto& file) { return file.changed; }) ==
           std::stoi(cut) ? 0 : 8;
  }
  if (action == "return" || action == "resolve" || action == "retry") {
    am::application::JobServiceOptions o;
    o.poll_backup_schedule = false;
    o.file_test_hooks.emplace().point = [&](auto step) -> am::Result<void> {
      if ((step == am::commit::FaultPoint::after_prepared && cut == "prepared") ||
          (step == am::commit::FaultPoint::before_replace && cut == "before_zip") ||
          (step == am::commit::FaultPoint::after_replace && cut == "after_zip")) std::_Exit(73);
      return {};
    };
    auto owner = take(am::application::JobService::open(root,o,writable()));
    auto& cat = owner.catalog();
    if (action == "return") {
      auto edit = take(cp::inspect(options,copy.id,cp::Scan::full));
      cp::Return request{copy.id,"part.stl",edit.files.front().sha256,cp::Action::replace,false,true};
      auto spec = take(cp::prepare(options,cat,request));
      auto job = take(owner.enqueue(spec));
      options.point("queued");
      take(owner.run({},am::jobs::RunMode::keep_session,job.job_id));
      options.point("finished");
    }
    if (action == "retry")
      take(owner.run({},am::jobs::RunMode::keep_session,cut));
    auto result = cp::reconcile(options,cat,copy.id);
    auto snap = take(cat.library().assets().snapshot(copy.asset));
    std::cout << snap.revision() << '\n';
    if (!result) return 9;
    return result->pending_job.empty() ? 0 : 10;
  }
  return 6;
} catch (const std::exception& e) {
  std::cerr << e.what() << '\n';
  return 7;
}
