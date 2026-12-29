#include "detail.hpp"
#include <charconv>

namespace am::backup {
namespace {
std::int64_t interval(std::string_view value) {
  if(value.size()<2 || (value.back()!='h' && value.back()!='d'))
    throw detail::error(Errc::invalid_argument,"am.backup.schedule_invalid");
  std::int64_t number=0;
  const auto parsed=std::from_chars(value.data(),value.data()+value.size()-1,number);
  const std::int64_t unit=value.back()=='h'?3600:86400;
  if(parsed.ec!=std::errc{} || parsed.ptr!=value.data()+value.size()-1 || number<1 ||
      number>std::numeric_limits<std::int64_t>::max()/unit)
    throw detail::error(Errc::invalid_argument,"am.backup.schedule_invalid");
  return number*unit;
}
Json time(const std::optional<std::int64_t>& seconds) {
  if(!seconds)return nullptr;
  CommonOptions o;o.hooks.clock=[seconds]{return std::chrono::system_clock::time_point{std::chrono::seconds{*seconds}};};
  return detail::timestamp(o);
}
Json encoded(const std::optional<library::BackupSchedule>& schedule) {
  if(!schedule)return nullptr;
  const auto& s=*schedule;
  Json value{{"to",s.to},{"interval_seconds",s.interval_seconds},{"include_trash",s.include_trash},
    {"verify_source",s.verify_source},{"last_run",time(s.last_run)},{"last_success",time(s.last_success)},
    {"last_completeness",s.last_completeness?Json(*s.last_completeness):Json(nullptr)},
    {"last_outcome",s.last_outcome?Json(*s.last_outcome):Json(nullptr)},
    {"last_failure",time(s.last_failure)},{"last_error",s.last_error?Json(*s.last_error):Json(nullptr)}};
  return value;
}
} // namespace
Result<Outcome> set_schedule(const std::filesystem::path& root,const std::filesystem::path& destination,
                             std::string_view every,const BackupOptions& options) {
  return detail::guard<Outcome>([&] {
    const auto seconds=interval(every);
    const auto valid=detail::guard<void>([&]{detail::validate_destination(root,destination,true);});
    if(!valid)throw detail::error(Errc::invalid_argument,"am.backup.schedule_invalid").caused_by(valid.error());
    auto opening=options.storage;opening.mode=library::Mode::read_write;
    auto catalog=detail::take(catalog::Catalog::open(root,opening));
    library::BackupSchedule setting;setting.to=detail::u8(std::filesystem::absolute(destination));
    setting.interval_seconds=seconds;setting.include_trash=options.include_trash;setting.verify_source=options.verify_source;
    auto* state=catalog.library().database(library::DatabaseKind::state);
    detail::take(library::set_backup_schedule(state,setting));
    Outcome out;out.value={{"schedule",encoded(detail::take(library::backup_schedule(state)))},{"runs_only_with_jobs_run",true}};
    out.diagnostics=catalog.open_report().warnings;return out;
  });
}
Result<Outcome> show_schedule(const std::filesystem::path& root,const CommonOptions& options) {
  return detail::guard<Outcome>([&] {
    auto opening=options.storage;opening.mode=library::Mode::read_only;
    auto opened=detail::take(library::Library::open(root,opening));
    auto* state=opened.database(library::DatabaseKind::state);
    if(!state)throw detail::error(Errc::unsupported,"am.backup.schedule_unavailable");
    Outcome out;out.value={{"schedule",encoded(detail::take(library::backup_schedule(state)))},{"runs_only_with_jobs_run",true}};return out;
  });
}
Result<Outcome> clear_schedule(const std::filesystem::path& root,const CommonOptions& options) {
  return detail::guard<Outcome>([&] {
    auto opening=options.storage;opening.mode=library::Mode::read_write;
    auto catalog=detail::take(catalog::Catalog::open(root,opening));
    detail::take(library::clear_backup_schedule(catalog.library().database(library::DatabaseKind::state)));
    Outcome out;out.value={{"schedule",nullptr},{"runs_only_with_jobs_run",true}};
    out.diagnostics=catalog.open_report().warnings;return out;
  });
}
} // namespace am::backup
