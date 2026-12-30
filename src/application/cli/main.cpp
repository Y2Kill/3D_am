#include <set>
#include <CLI/CLI.hpp>
#include "metadata_commands.hpp"
#include "am/services/metadata/attention.hpp"
#include "file_commands.hpp"
#include <algorithm>
#include <array>
#include <chrono>
#include <atomic>
#include <cerrno>
#include <cstdio>
#include <condition_variable>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iomanip>
#include <sstream>
#include <map>
#include <mutex>
#include <stdexcept>
#include <thread>

#include "am/application/asset_service.hpp"
#include "am/application/catalog_session.hpp"
#include "am/application/development.hpp"
#include "am/application/export_service.hpp"
#include "am/application/feature_service.hpp"
#include "am/application/import_service.hpp"
#include "am/application/job_service.hpp"
#include "am/application/library_service.hpp"
#include "am/application/library_list.hpp"
#include "am/application/logging.hpp"
#include "am/application/user_config.hpp"
#include "am/application/lookup_service.hpp"
#include "am/application/query_service.hpp"
#include "am/application/match_service.hpp"
#include "am/automation/command_registry.hpp"
#include "am/services/backup/backup.hpp"
#include "am/foundation/version.hpp"
#ifdef _WIN32
#include <windows.h>
#include <fcntl.h>
#include <io.h>
#else
#include <csignal>
#include <fcntl.h>
#include <unistd.h>
#endif
#ifdef AM_DIAGNOSTIC_CLI_TEST_HOOK
void install_diagnostic_cli_test_hook(am::application::DiagnosticOptions&);
#endif
namespace {
namespace app = am::application;
using app::Json;
std::filesystem::path path(const std::string& s) { return std::filesystem::path(std::u8string(s.begin(), s.end())); }
std::mutex job_console_mutex;
#ifdef _WIN32
std::mutex job_signal_mutex;
HANDLE job_signal_event = nullptr;
BOOL WINAPI jobs_console_handler(DWORD signal) {
  if (signal != CTRL_C_EVENT && signal != CTRL_BREAK_EVENT) return FALSE;
  try {
    const std::lock_guard lock(job_signal_mutex);
    return job_signal_event && SetEvent(job_signal_event) ? TRUE : FALSE;
  } catch (...) {
    return FALSE;
  }
}
#else
volatile std::sig_atomic_t job_signal_fd = -1;
void jobs_signal_handler(int) {
  const int saved = errno;
  const int fd = job_signal_fd;
  if (fd >= 0) {
    const char value = 1;
    (void)::write(fd, &value, 1);
  }
  errno = saved;
}
#endif
class JobSignals {
 public:
  JobSignals() {
#ifdef _WIN32
    event_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!event_) throw std::runtime_error("Signal event could not be created");
    {
      const std::lock_guard lock(job_signal_mutex);
      job_signal_event = event_;
    }
    if (!SetConsoleCtrlHandler(jobs_console_handler, TRUE)) {
      close();
      throw std::runtime_error("Console signal handler could not be installed");
    }
    registered_ = true;
#else
    if (::pipe(pipe_) != 0) throw std::runtime_error("Signal pipe could not be created");
    const int flags = fcntl(pipe_[1], F_GETFL);
    if (flags < 0 || fcntl(pipe_[1], F_SETFL, flags | O_NONBLOCK) < 0) {
      close();
      throw std::runtime_error("Signal pipe could not be configured");
    }
    job_signal_fd = pipe_[1];
    struct sigaction action{};
    action.sa_handler = jobs_signal_handler;
    sigemptyset(&action.sa_mask);
    if (sigaction(SIGINT, &action, &previous_int_) != 0) {
      close();
      throw std::runtime_error("Interrupt handler could not be installed");
    }
    int_registered_ = true;
    if (sigaction(SIGTERM, &action, &previous_term_) != 0) {
      close();
      throw std::runtime_error("Termination handler could not be installed");
    }
    term_registered_ = true;
#endif
    try {
      listener_ = std::thread([this] {
#ifdef _WIN32
        if (WaitForSingleObject(event_, INFINITE) != WAIT_OBJECT_0) return;
#else
        char value = 0;
        ssize_t count = 0;
        do {
          count = ::read(pipe_[0], &value, 1);
        } while (count < 0 && errno == EINTR);
        if (count != 1 || value == 0) return;
#endif
        if (disposing_.load()) return;
        source_.request_stop();
        const std::lock_guard lock(job_console_mutex);
        std::cerr << app::message_text("am.jobs.waiting_safe_point") << '\n';
      });
    } catch (...) {
      close();
      throw;
    }
  }
  ~JobSignals() { close(); }
  JobSignals(const JobSignals&) = delete;
  JobSignals& operator=(const JobSignals&) = delete;
  std::stop_token token() const noexcept { return source_.get_token(); }

 private:
  std::stop_source source_;
  std::thread listener_;
  std::atomic<bool> disposing_{false};
#ifdef _WIN32
  HANDLE event_ = nullptr;
  bool registered_ = false;
#else
  int pipe_[2]{-1, -1};
  struct sigaction previous_int_{}, previous_term_{};
  bool int_registered_ = false, term_registered_ = false;
#endif
  void close() noexcept {
    disposing_ = true;
#ifdef _WIN32
    if (registered_) {
      SetConsoleCtrlHandler(jobs_console_handler, FALSE);
      registered_ = false;
    }
    {
      const std::lock_guard lock(job_signal_mutex);
      job_signal_event = nullptr;
    }
    if (event_) SetEvent(event_);
#else
    if (int_registered_) {
      sigaction(SIGINT, &previous_int_, nullptr);
      int_registered_ = false;
    }
    if (term_registered_) {
      sigaction(SIGTERM, &previous_term_, nullptr);
      term_registered_ = false;
    }
    job_signal_fd = -1;
    if (pipe_[1] >= 0) {
      const char value = 0;
      (void)::write(pipe_[1], &value, 1);
    }
#endif
    if (listener_.joinable()) listener_.join();
#ifdef _WIN32
    if (event_) {
      CloseHandle(event_);
      event_ = nullptr;
    }
#else
    for (auto& fd : pipe_)
      if (fd >= 0) {
        ::close(fd);
        fd = -1;
      }
#endif
  }
};
void print_job_event(const am::jobs::JobEvent& event) {
  if (event.import_progress) return;  // Import progress is text-only in import run.
  const char* key = event.kind == am::jobs::EventKind::started    ? "am.jobs.event.started"
                    : event.kind == am::jobs::EventKind::progress ? "am.jobs.event.progress"
                    : event.kind == am::jobs::EventKind::finished ? "am.jobs.event.finished"
                                                                  : "am.jobs.event.state_changed";
  const std::lock_guard lock(job_console_mutex);
  std::cerr << app::message_text(key) << ": " << event.job.job_id << ' ' << event.job.type << ' '
            << am::contracts::job_state_name(event.job.state);
  if (event.kind == am::jobs::EventKind::progress) {
    std::cerr << ' ';
    if (event.job.progress.done)
      std::cerr << *event.job.progress.done;
    else
      std::cerr << '?';
    std::cerr << '/';
    if (event.job.progress.total)
      std::cerr << *event.job.progress.total;
    else
      std::cerr << '?';
    std::cerr << ' ' << event.job.progress.unit;
    if (event.rate) std::cerr << " (" << *event.rate << "/s)";
  }
  std::cerr << '\n';
}
class ImportConsole {
#ifdef _WIN32
  const bool tty_ = _isatty(_fileno(stderr)) != 0;
#else
  const bool tty_ = isatty(STDERR_FILENO) != 0;
#endif
  std::size_t width_ = 0;
  std::map<std::string, std::string> active_;
  std::set<std::string> missing_;
  std::condition_variable_any tick_;
  std::jthread timer_;

  // Long host reads and verification need a heartbeat even without byte deltas.
  void redirected(const std::string& id, std::string text) {
    active_[id] = std::move(text);
    if (timer_.joinable()) return;
    std::cerr << active_.at(id) << '\n';
    timer_ = std::jthread([this](std::stop_token stop) {
      std::unique_lock lock(job_console_mutex);
      while (!stop.stop_requested()) {
        tick_.wait_for(lock, stop, std::chrono::seconds(10), [] { return false; });
        if (stop.stop_requested() || active_.empty()) continue;
        const char* separator = "";
        for (const auto& item : active_) {
          std::cerr << separator << item.second;
          separator = " | ";
        }
        std::cerr << '\n';
      }
    });
  }
 public:
  void print(const am::jobs::JobEvent& event, bool json) {
    if (event.job.state == am::contracts::JobState::waiting_resources && event.job.error_json) {
      const auto reason = Json::parse(*event.job.error_json, nullptr, false);
      if (reason.is_object() && reason.value("message_id", "") == "am.import.source_unavailable") {
        const std::lock_guard lock(job_console_mutex);
        active_.erase(event.job.job_id);
        if (width_) std::cerr << '\n';
        width_ = 0;
        const auto root = reason.value("detail", "");
        if (missing_.insert(root).second)
          std::cerr << app::message_text("am.import.source_unavailable") << ' ' << root << '\n';
        return;
      }
    }
    if (json) return print_job_event(event);
    if (!event.import_progress) {
      {
        const std::lock_guard lock(job_console_mutex);
        if (width_) std::cerr << '\n';
        width_ = 0;
        if (event.kind == am::jobs::EventKind::finished) active_.erase(event.job.job_id);
      }
      return print_job_event(event);
    }
    const std::lock_guard lock(job_console_mutex);
    const auto& live = *event.import_progress;
    const auto& p = live.progress;
    const auto percent = *p.total ? 100.0 * static_cast<double>(*p.done) / static_cast<double>(*p.total)
                                  : (p.stage == "committing" ? 100.0 : 0.0);
    std::ostringstream line;
    line << "asset " << live.asset << '/' << live.assets << ' ' << p.stage << ' '
         << std::fixed << std::setprecision(1) << percent << "% " << live.bytes_per_second / 1e6 << " MB/s";
    const auto text = line.str();
    if (tty_) {
      std::cerr << '\r' << text << std::string(width_ > text.size() ? width_ - text.size() : 0, ' ') << std::flush;
      width_ = text.size();
    } else redirected(event.job.job_id, text);
  }
};
void print_error(const am::Error& e, bool verbose) {
  if(e.severity>=am::Severity::error)AM_LOG(error,"cli","cli.error","Command error",{},&e);
  std::cerr << app::message_text(e) << '\n';
  if (verbose) std::cerr << am::to_log_string(e) << '\n';
}
Json error_value(const am::Error& e) {
  auto j = app::error_json(e);
  if (j) return std::move(j).value();
  return Json{{"code", "am.resource_exhausted"}, {"message_id", "am.app.out_of_memory"}, {"detail", ""}};
}
void print_diagnostics(const app::AssetOutcome& result, bool verbose) {
  const auto& report = result.value.contains("verification") ? result.value["verification"] : result.value;
  if (report.contains("v3_findings"))
    for (const auto& finding : report["v3_findings"]) {
      std::cerr << finding["severity"].get<std::string>() << ' ' << finding["rule"].get<std::string>() << ' '
                << finding["pointer"].get<std::string>() << ": "
                << app::message_text(finding["message_id"].get_ref<const std::string&>()) << '\n';
      if (verbose) std::cerr << finding["detail"].get<std::string>() << '\n';
    }
  for (const auto& error : result.diagnostics) {
    if (error.message_id == "am.library.damaged_preserved" && report.contains("damaged_preserved")) continue;
    bool shown = false;
    if (report.contains("v3_findings"))
      for (const auto& finding : report["v3_findings"])
        if (finding["message_id"] == error.message_id) shown = true;
    if (!shown)
      print_error(error, verbose);
    else if (verbose)
      std::cerr << am::to_log_string(error) << '\n';
  }
}
// T-055: restore plans as a table with per-class totals; --json keeps the
// T-039 form. Long lists show the first rows only (hypothesis, not a norm).
constexpr std::size_t restore_rows_shown = 50;
std::string restore_cell(const Json& value) {
  if (value.is_null()) return "-";
  if (value.is_string()) return value.get<std::string>();
  return value.dump();
}
std::string restore_key(const Json& key) {
  std::string out;
  for (const auto& [name, value] : key.items()) {
    if (!out.empty()) out += ", ";
    out += name + "=" + restore_cell(value);
  }
  return out;
}
std::string label(std::string_view id) { return std::string(app::message_text(id)); }
// Column width in code points (UTF-8 continuation bytes are not counted), so
// non-ASCII values do not shift the columns (T-057). East Asian wide characters
// and combining marks are not accounted for: no character width tables.
std::size_t display_width(std::string_view text) {
  return static_cast<std::size_t>(std::count_if(text.begin(), text.end(), [](char c) {
    return (static_cast<unsigned char>(c) & 0xC0u) != 0x80u;
  }));
}
void print_restore_rows(const std::vector<std::string>& header, const std::vector<std::vector<std::string>>& rows,
                        const std::map<std::string, std::size_t>& totals, bool verbose) {
  const auto shown = verbose ? rows.size() : std::min(rows.size(), restore_rows_shown);
  std::vector<std::size_t> width(header.size());
  for (std::size_t c = 0; c < header.size(); ++c) width[c] = display_width(header[c]);
  for (std::size_t r = 0; r < shown; ++r)
    for (std::size_t c = 0; c < header.size(); ++c) width[c] = std::max(width[c], display_width(rows[r][c]));
  auto line = [&](const std::vector<std::string>& cells) {
    std::string text;
    for (std::size_t c = 0; c < cells.size(); ++c) {
      text += cells[c];
      if (c + 1 < cells.size()) text += std::string(width[c] - display_width(cells[c]) + 2, ' ');
    }
    std::cout << text << '\n';
  };
  line(header);
  for (std::size_t r = 0; r < shown; ++r) line(rows[r]);
  if (shown < rows.size())
    std::cout << app::message_text("am.backup.restore_folded") << ' ' << shown << " / " << rows.size() << '\n';
  std::cout << app::message_text("am.backup.restore_totals") << ':';
  bool first = true;
  for (const auto& [name, count] : totals) { std::cout << (first ? " " : ", ") << name << ' ' << count; first = false; }
  std::cout << '\n';
}
void print_restore(const Json& j, bool verbose) {
  std::cout << app::message_text("am.backup.restore_summary") << '\n';
  if (j.contains("assets") && j["assets"].is_array()) {
    std::vector<std::vector<std::string>> rows;
    std::map<std::string, std::size_t> totals;
    for (const auto& asset : j["assets"]) {
      const auto cls = restore_cell(asset.value("class", Json()));
      rows.push_back({restore_cell(asset.value("asset_id", Json())), cls, restore_cell(asset.value("action", Json())),
                      restore_cell(asset.value("result", Json()))});
      if (asset.contains("reason")) rows.back().back() += " (" + asset.at("reason").get<std::string>() + ")";
      ++totals[cls];
    }
    std::cout << app::message_text("am.backup.restore_assets_section") << '\n';
    print_restore_rows({label("am.backup.label.asset_id"), label("am.backup.label.class"), label("am.backup.label.action"),
                        label("am.backup.label.result")}, rows, totals, verbose);
  }
  if (j.contains("userdata") && j["userdata"].is_object()) {
    const auto& u = j["userdata"];
    std::vector<std::vector<std::string>> rows;
    std::map<std::string, std::size_t> totals;
    if (u.contains("rows"))
      for (const auto& row : u["rows"]) {
        const auto cls = restore_cell(row.value("class", Json()));
        rows.push_back({restore_cell(row.value("table", Json())), restore_key(row.value("key", Json::object())), cls,
                        restore_cell(row.value("action", Json())), restore_cell(row.value("result", Json()))});
        ++totals[cls];
      }
    std::cout << app::message_text("am.backup.restore_userdata_section") << '\n';
    print_restore_rows({label("am.backup.label.table"), label("am.backup.label.key"), label("am.backup.label.class"),
                        label("am.backup.label.action"), label("am.backup.label.result")}, rows, totals, verbose);
    std::cout << app::message_text("am.backup.label.inserted") << ": " << restore_cell(u.value("inserted", Json())) << '\n'
              << app::message_text("am.backup.label.updated") << ": " << restore_cell(u.value("updated", Json())) << '\n'
              << app::message_text("am.backup.label.committed") << ": " << restore_cell(u.value("committed", Json())) << '\n';
  }
  if (j.contains("dry_run")) std::cout << app::message_text("am.backup.label.dry_run") << ": " << restore_cell(j["dry_run"]) << '\n';
}
void print_text(const std::string& command, const app::AssetOutcome& result, bool verbose) {
  const auto& j = result.value;
  if (command == "thumbnail") {
    if (j.at("reason").is_null())
      std::cout << j.at("file_id").get<std::string>() << ' ' << j.at("key").get<std::string>()
                << (j.at("cache_hit").get<bool>() ? " (cached)" : "") << '\n';
    else
      std::cout << j.at("reason").get<std::string>() << '\n';
  } else if (command == "export") {
    std::cout << app::message_text("am.export.summary") << '\n';
    for (const auto& asset : j.at("assets")) {
      std::cout << asset.at("asset_id").get<std::string>() << ' ' << asset.at("status").get<std::string>();
      if (asset.contains("target_name")) std::cout << ' ' << asset.at("target_name").get<std::string>();
      if (asset.contains("error") && asset.at("error").is_object())
        std::cout << ' ' << app::message_text(asset.at("error").value("message_id",std::string{}));
      std::cout << '\n';
    }
  } else if (command == "library restore-assets" || command == "library restore-userdata") {
    print_restore(j, verbose);
  } else if (command.starts_with("library backup-schedule")) {
    std::cout << j.dump(2) << '\n' << app::message_text("am.backup.schedule_jobs_run") << '\n';
  } else if (command == "library backup" || command == "library verify-backup" || command == "library restore-backup") {
    if(j.value("queued",false)) {std::cout << app::message_text("am.backup.queued") << ' ' << j.at("job_id").get<std::string>() << '\n';return;}
    std::cout << app::message_text("am.backup.summary") << '\n';
    constexpr std::array labels{
      std::pair{"library_id","am.backup.label.library_id"},std::pair{"path","am.backup.label.path"},
      std::pair{"level","am.backup.label.level"},std::pair{"completeness","am.backup.label.completeness"},
      std::pair{"assets","am.backup.label.assets"},std::pair{"restored","am.backup.label.restored"},
      std::pair{"verified","am.backup.label.verified"}};
    for (const auto& [key,message_id] : labels) if (j.contains(key)) {
      std::cout << app::message_text(message_id) << ": ";
      if (j[key].is_string()) std::cout << j[key].get<std::string>(); else std::cout << j[key].dump();
      std::cout << '\n';
    }
    for (const auto* key : {"damaged_assets","skipped_damaged"}) {
      if (!j.contains(key)) continue;
      for (const auto& loss : j.at(key))
        if (loss.contains("reason"))
          std::cout << loss.at("asset_id").get<std::string>() << "  " << loss.at("reason").get<std::string>() << '\n';
    }
    if (j.value("config_damaged",false)) std::cout << "am-library.toml  " << app::message_text("am.backup.check_failed") << '\n';
    if (j.value("userdata_damaged",false)) std::cout << "userdata.sqlite  " << app::message_text("am.backup.database_invalid") << '\n';
  } else if(command=="analyze") {
    std::cout<<app::message_text("am.analyze.summary")<<": "<<j.dump()<<'\n';
  } else if (command == "import run") {
    std::cout << app::message_text("am.jobs.label.job_id") << ": " << j.at("job_id").get<std::string>() << '\n';
    for (const auto& row : j.at("candidates")) {
      std::cout << row.at("candidate_id").get<std::string>() << ' ' << row.at("status").get<std::string>();
      if (row.contains("asset_id") && row["asset_id"].is_string()) std::cout << ' ' << row["asset_id"].get<std::string>();
      std::cout << '\n';
    }
  } else if (command == "dedup review save" || command == "dedup review delete") {
    std::cout << (command == "dedup review save" ? "Saved review " : "Deleted review ")
              << j.at("review_id").get<std::string>();
    if (j.contains("name")) std::cout << ' ' << j.at("name").get<std::string>();
    std::cout << '\n';
  } else if (command == "import scan") {
    std::cout << app::message_text("am.import.scan_summary") << ": " << j.dump() << '\n';
  } else if (command.starts_with("features ")) {
    if (j.contains("job_id")) std::cout << "Job: " << j.at("job_id") << "; state: " << j.at("state") << '\n';
    const auto& values = j.contains("result") ? j.at("result") : j;
    std::vector<std::vector<std::string>> rows;
    for (const auto* key : {"images", "with_features", "without_features", "unsupported", "corrupt", "limit_exceeded",
                            "decoded", "cache_hits"})
      if (values.contains(key)) rows.push_back({key, values.at(key).dump()});
    print_restore_rows({"Images", "Count"}, rows, {}, true);
  } else if (command == "library copy") {
    if (j.at("error").is_null()) {
      const auto& source = j.at("source");
      std::cout << "Copied asset " << source.at("asset_id").get<std::string>()
                << " (revision " << source.at("revision") << ")\n"
                << "New asset ID: " << j.at("asset_id").get<std::string>() << '\n'
                << label("am.app.label.revision") << ": " << j.at("revision") << '\n'
                << label("am.app.label.file_count") << ": " << j.at("files").size() << '\n';
      if (verbose && j.contains("verification")) {
        const auto& report = j.at("verification");
        for (const auto* level : {"v1", "v2", "v3"})
          std::cout << level << ": " << report.at(level).get<std::string>() << '\n';
        std::cout << label("am.app.label.container_verification") << ": "
                  << report.at("container_verification").get<std::string>() << '\n';
        for (const auto& stream : report.at("v4"))
          std::cout << stream.at("id").get<std::string>() << ' ' << stream.at("path").get<std::string>()
                    << ' ' << stream.at("status").get<std::string>() << '\n';
      }
    }
  } else if (command.starts_with("library ")) {
    for (const auto& [key, value] : j.items()) {
      if (key == "damaged_preserved") {
        std::cout << app::message_text("am.library.damaged_preserved") << ": " << value.at("count")
                  << " (" << value.at("bytes").get<std::string>() << " bytes)\n";
        continue;
      }
      std::cout << app::message_text(std::string("am.app.label.") + key) << ": ";
      if (value.is_string()) std::cout << value.get<std::string>();
      else std::cout << value.dump();
      std::cout << '\n';
    }
  } else if (command == "validate" || command == "verify") {
    for (auto key : {"v1", "v2", "v3"})
      if (j.contains(key)) std::cout << key << ": " << j[key].get<std::string>() << '\n';
    if (j.contains("container_verification"))
      std::cout << app::message_text("am.app.label.container_verification") << ": "
                << j["container_verification"].get<std::string>() << '\n';
    if (j.contains("v4"))
      for (const auto& stream : j.at("v4"))
        if (stream.at("path") == "" && stream.at("status") == "unverifiable")
          std::cout << app::message_text("am.app.unknown_file_id") << ' ' << stream.at("id").get<std::string>() << '\n';
  } else {
    if (command == "inspect")
      for (auto key : {"v1", "v2"}) std::cout << key << ": " << j.at(key).get<std::string>() << '\n';
    for (auto key : {"asset_id", "revision", "format_support", "created_at", "modified_at", "title", "file_count",
                     "historical_file_count", "input_count", "history_entry_count", "path"})
      if (j.contains(key)) {
        std::cout << app::message_text(std::string("am.app.label.") + key) << ": ";
        if (j[key].is_string())
          std::cout << j[key].get<std::string>();
        else
          std::cout << j[key];
        std::cout << '\n';
      }
    if (j.contains("format"))
      std::cout << app::message_text("am.app.label.format") << ": " << j["format"]["version"]["major"] << '.'
                << j["format"]["version"]["minor"] << '\n';
    if (j.contains("files"))
      for (const auto& f : j["files"])
        std::cout << f["id"].get<std::string>() << ' ' << f["path"].get<std::string>() << ' '
                  << f["size_bytes"].get<std::string>() << ' ' << f["origin_kind"].get<std::string>() << '\n';
    if (j.contains("extracted"))
      for (const auto& f : j["extracted"])
        std::cout << f["id"].get<std::string>() << ' ' << f["path"].get<std::string>() << '\n';
  }
  print_diagnostics(result, verbose);
}
}  // namespace
int main(int argc, char** argv) {
#ifdef _WIN32
  SetConsoleOutputCP(CP_UTF8);
#else
  // Report a closed pipe through the same exit code as other output failures.
  std::signal(SIGPIPE, SIG_IGN);
#endif
  CLI::App cli{"3D/2D asset catalog"};
  cli.footer("Exit codes: 0 success, 1 failed check, 2 usage error, 3 partial check, 4 operation not completed.");
  argv = cli.ensure_utf8(argv);
  bool json = false, verbose = false;
  std::string selected_command = "asset";
  int code = 0;
  struct LogLifetime {
    int& code;
    std::chrono::steady_clock::time_point start=std::chrono::steady_clock::now();
    ~LogLifetime(){AM_LOG(info,"cli","app.exit","CLI exited",{{"exit_code",static_cast<std::int64_t>(code)},{"duration_ms",static_cast<std::int64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now()-start).count())}});am::log::set_sink(nullptr);}
  } log_lifetime{code};
  auto finish = [&] {
    std::cout.flush();
    if (std::fflush(stdout) != 0 || std::ferror(stdout) || !std::cout) {
      std::cerr << app::message_text("am.app.io_error") << '\n';
      code = 4;
    }
    return code;
  };
  std::string log_directory,log_level="info";
  bool no_log = false;
  cli.add_flag("--no-log", no_log, "Disable the process log");
  cli.add_option("--log-dir",log_directory,"Write the process log to this directory")->envname("AM_LOG_DIR");
  cli.add_option("--log-level",log_level,"Minimum process log level")->envname("AM_LOG_LEVEL")->check(CLI::IsMember({"trace","debug","info","warning","error","critical"}));
  bool logging_initialized=false,diagnostic_dry_run=false;
  const bool explicit_log_directory=std::any_of(argv+1,argv+argc,[](const char* value){const auto option=std::string_view(value);return option=="--log-dir" || option.starts_with("--log-dir=");});
  auto initialize_logging=[&]{
    if(logging_initialized)return;
    logging_initialized=true;
#ifdef _WIN32
    // CLI11 has assigned option values, but no command has produced output yet.
    if (json && _setmode(_fileno(stdout), _O_BINARY) == -1)
      std::cout.setstate(std::ios::badbit);
#endif
    if (!diagnostic_dry_run && !no_log) {
      app::LoggingOptions options;
      if (!log_directory.empty()) options.directory = path(log_directory);
      else if (auto dir = app::default_log_dir()) options.directory = *dir;
      for(unsigned i=0;i<6;++i)if(am::log::level_name(static_cast<am::log::Level>(i))==log_level)options.level=static_cast<am::log::Level>(i);
      if ((options.directory.empty() || !app::open_file_log(options)) && verbose)
        std::cerr << app::message_text("am.log.open_failed") << '\n';
    }
    std::string command;auto* current=&cli;
    while(!current->get_subcommands().empty()){current=current->get_subcommands().front();if(!command.empty())command+=' ';command+=current->get_name();}
    if (command.empty()) command = selected_command;
    selected_command=command;
#ifdef _WIN32
    const std::string os="windows";
#else
    const std::string os="linux";
#endif
#if defined(_M_ARM64) || defined(__aarch64__)
    const std::string arch="arm64";
#elif defined(_M_X64) || defined(__x86_64__)
    const std::string arch="x86_64";
#else
    const std::string arch="other";
#endif
    AM_LOG(info,"cli","app.start","CLI started",{{"version",std::string(am::kAppVersion)},{"command",command},{"os",os},{"arch",arch}});
  };
  bool version_requested = false;
  auto* version_flag = cli.add_flag("--version", version_requested, "Print the build version");
  cli.add_flag("--json", json, "Print version as a UTF-8 JSON object")->needs(version_flag);
  cli.add_flag("--verbose", verbose, "Include version diagnostics")->needs(version_flag);
  cli.parse_complete_callback([&] {
    if (version_requested && !cli.get_subcommands().empty())
      throw CLI::ValidationError("--version", "Cannot be combined with a command");
    if (!version_requested && cli.get_subcommands().empty())
      throw CLI::ValidationError("command", "A command is required");
    if (version_requested) selected_command = "version";
    initialize_logging();
  });
  cli.callback([&] {
    if (!version_requested) return;
    auto result = app::development_command(json ? "version-json" : "version", {});
    if (!result) {
      print_error(result.error(), verbose);
      code = 4;
      return;
    }
    std::cout << result->text;
    code = result->exit_code;
  });
  add_metadata_commands(cli, json, verbose, code, [](auto fn){ JobSignals signals; fn(signals.token()); });
  auto render = [&](const std::string& command, am::Result<app::AssetOutcome> result) {
    selected_command = command;
    if (!result) {
      code = static_cast<int>(app::error_exit_code(result.error()));
      if (result.error().message_id == "am.library.config_invalid") code = 1;
      if (json) std::cout << Json{{"command", command}, {"error", error_value(result.error())}}.dump() << '\n';
      print_error(result.error(), verbose);
      return;
    }
    code = static_cast<int>(result->status);
    if (json) {
      // The owned result is completed in place and streamed: no copy of the
      // document and no intermediate string (T-056); bytes equal j.dump().
      auto& j = result->value;
      Json state_warnings = Json::array();
      for (const auto& diagnostic : result->diagnostics)
        if (diagnostic.message_id == "am.library.state_recreated" || diagnostic.message_id == "am.storage.publish_not_durable")
          state_warnings.push_back(error_value(diagnostic));
      if (!state_warnings.empty()) j["warnings"] = std::move(state_warnings);
      if (command != "validate" && command != "verify" && command != "library verify" &&
          (result->status == app::ExitCode::check_failed || result->status == app::ExitCode::operation_failed)) {
        const auto failure = std::ranges::find_if(result->diagnostics, [](const am::Error& diagnostic) {
          return diagnostic.severity == am::Severity::error || diagnostic.severity == am::Severity::critical;
        });
        if (failure != result->diagnostics.end()) j["error"] = error_value(*failure);
      }
      j["command"] = command;
      std::cout << j << '\n';
      print_diagnostics(*result, verbose);
    } else
      print_text(command, *result, verbose);
  };
  auto presentation = [&](CLI::App* cmd, bool lines = false) {
    cmd->add_flag("--json", json, lines ? "Print UTF-8 JSON Lines" : "Print one UTF-8 JSON object");
    cmd->add_flag("--verbose", verbose, "Include technical details and causes");
  };
  auto render_jobs = [&](const std::string& command, am::Result<app::JobCommandOutcome> result) {
    selected_command=command;
    if(!result){
      render(command, result.error());
      return;
    }
    code=static_cast<int>(result->status);
    if(json){
      auto encoded = result->json.empty() ? result->value.dump() : result->json;
      encoded.pop_back();
      std::cout << encoded << ",\"command\":" << Json(command).dump() << "}\n";
    } else {
      for (const auto& [key, value] : result->value.items()) {
        std::cout << app::message_text("am.jobs.label." + key) << ": ";
        if (value.is_string())
          std::cout << value.get<std::string>();
        else
          std::cout << value.dump();
        std::cout << '\n';
      }
      if (command == "jobs show" && !result->records.empty()) {
        const auto& record = result->records.front();
        for (const auto& [key, value] :
             std::array<std::pair<std::string, std::optional<std::string>>, 4>{{{"params", record.params_json},
                                                                                {"decision", record.decision_json},
                                                                                {"result", record.result_json},
                                                                                {"error", record.error_json}}})
          std::cout << app::message_text("am.jobs.label." + key) << ": " << value.value_or("null") << '\n';
      }
    }
    for (const auto& diagnostic : result->diagnostics) print_error(diagnostic, verbose);
  };
  auto* jobs = cli.add_subcommand("jobs", "Run and manage persistent background jobs");
  jobs->require_subcommand(1);
  std::string jobs_list_root, jobs_parent;
  std::vector<std::string> jobs_states;
  bool jobs_all = false;
  auto* job_list = jobs->add_subcommand("list", "List queued jobs and parent progress");
  job_list->add_option("dir", jobs_list_root)->required();
  std::vector<std::string> state_names;
  for (auto name : am::contracts::job_state_names) state_names.emplace_back(name);
  job_list->add_option("--state", jobs_states)->check(CLI::IsMember(state_names));
  job_list->add_option("--parent", jobs_parent);
  job_list->add_flag("--all", jobs_all, "Include finished jobs and children");
  presentation(job_list);
  job_list->callback([&] {
    am::contracts::JobFilter filter;
    for (const auto& state : jobs_states) filter.states.push_back(*am::contracts::parse_job_state(state));
    if (!jobs_parent.empty()) filter.parent_id = jobs_parent;
    render_jobs("jobs list", app::list_jobs(path(jobs_list_root), filter, jobs_all));
  });
  std::string jobs_show_root, jobs_show_id;
  auto* job_show = jobs->add_subcommand("show", "Show a complete job record");
  job_show->add_option("dir", jobs_show_root)->required();
  job_show->add_option("id", jobs_show_id)->required();
  presentation(job_show);
  job_show->callback([&] { render_jobs("jobs show", app::show_job(path(jobs_show_root), jobs_show_id)); });
  std::string jobs_run_root, jobs_profile = "balanced";
  unsigned jobs_parallel = 0;
  auto* job_run = jobs->add_subcommand("run", "Run queued jobs until idle or interrupted");
  job_run->add_option("dir", jobs_run_root)->required();
  job_run->add_option("--profile", jobs_profile)->check(CLI::IsMember({"economy", "balanced", "performance"}));
  auto* parallel = job_run->add_option("--jobs", jobs_parallel)->check(CLI::PositiveNumber);
  presentation(job_run);
  job_run->callback([&] {
    JobSignals signals;
    app::JobServiceOptions options;
    options.profile = jobs_profile == "economy"       ? am::jobs::Profile::economy
                      : jobs_profile == "performance" ? am::jobs::Profile::performance
                                                      : am::jobs::Profile::balanced;
    if (parallel->count()) options.parallel_jobs = jobs_parallel;
    options.on_event = print_job_event;
    render_jobs("jobs run", app::run_jobs(path(jobs_run_root), options, signals.token()));
  });
  std::string feature_root, status_root;
  am::match::FeatureOptions feature_options;
  bool feature_all = false;
  auto* features = cli.add_subcommand("features", "Build and inspect cached image features");
  features->require_subcommand(1);
  auto* feature_build = features->add_subcommand("build", "Build cached image hashes as a resumable job");
  feature_build->add_option("library", feature_root)->required();
  auto* feature_assets = feature_build->add_option("--asset", feature_options.assets)->expected(-1);
  feature_build->add_flag("--all", feature_all)->excludes(feature_assets);
  feature_build->add_flag("--retry-failed", feature_options.retry_failed);
  feature_build->add_option("--max-image-bytes", feature_options.limits.max_bytes)->check(CLI::NonNegativeNumber);
  feature_build->add_option("--max-image-pixels", feature_options.limits.max_pixels)->check(CLI::NonNegativeNumber);
  presentation(feature_build);
  feature_build->callback([&] {
    JobSignals signals;
    feature_options.stop = signals.token();
    app::JobServiceOptions execution;
    execution.on_event = [&](const am::jobs::JobEvent& event) {
      if (event.kind == am::jobs::EventKind::progress && event.job.type == "features.build")
        std::cerr << app::message_text("am.features.progress") << ' ' << event.job.progress.done.value_or(0) << '/'
                  << event.job.progress.total.value_or(0) << '\n';
    };
    render("features build", app::features_library(path(feature_root), true, feature_options, execution));
  });
  auto* feature_status = features->add_subcommand("status", "Count current images with and without features");
  feature_status->add_option("library", status_root)->required();
  presentation(feature_status);
  feature_status->callback([&] { render("features status", app::features_library(path(status_root), false)); });

  app::FindOptions find_options;
  std::string find_root, find_json_path, find_config;
  std::vector<std::string> also;
  bool find_all = false;
  auto* find = cli.add_subcommand("find", "Search the library catalog");
  // A leading minus introduces a search exclusion even as the first token.
  find->allow_extras();
  // CLI11 interprets "-health:warn" as a cluster starting with help.
  // Keep the short flag only when the caller actually supplied "-h".
  if (std::any_of(argv + 1, argv + argc, [](std::string_view arg) { return arg.starts_with("-h") && arg != "-h"; }))
    find->set_help_flag("--help", "Print this help message and exit");
  // Exclusions must stay on this subcommand. Accept the shared log options locally too.
  find->add_flag("--no-log", no_log, "Disable the process log");
  find->add_option("--log-dir", log_directory, "Write the process log to this directory");
  find->add_option("--log-level", log_level, "Minimum process log level")
      ->check(CLI::IsMember({"trace", "debug", "info", "warning", "error", "critical"}));
  find->add_option("library", find_root, "Library path, or the expression with --all-libraries");
  auto* all_libraries = find->add_flag("--all-libraries", find_all, "Search libraries.toml");
  find->add_option("--config-dir", find_config, "Use this settings directory")->needs(all_libraries);
  find->add_option("--also", also, "Include another library (repeatable)")
      ->expected(1)->allow_extra_args(false)->take_all()->excludes(all_libraries);
  auto* find_text = find->add_option("text", find_options.text);
  find->add_option("--query-json", find_json_path)->excludes(find_text);
  find->add_option("--sort", find_options.sort);
  find->add_option("--limit", find_options.limit)->check(CLI::Range(1, 1000));
  auto* find_after = find->add_option("--after", find_options.after);
  find->add_flag("--count", find_options.count)->excludes(find_after);
  find->add_option("--facets", find_options.facets)->delimiter(',')->excludes(find_after);
  find->add_flag("--print-query", find_options.print);
  find->add_flag("--json", json, "Print UTF-8 JSON Lines");
  find->callback([&] {
    using QueryJson = am::catalog::query::Json;
    int version = std::ranges::find(find_options.facets, "review") != find_options.facets.end() ? 2 : 1;
    if (std::ranges::find(find_options.facets, "attention") != find_options.facets.end()) version = 4;
    auto select_version = [&](const QueryJson& q) {
      if (q.at("v") == 3) version = 4;
      if (version == 1 && q.at("v") == 2) version = 2;
    };
    auto record = [&](std::string type, QueryJson value) {
      value["format"] = "am-find-result";
      value["version"] = version;
      value["type"] = std::move(type);
      std::cout << value.dump() << '\n';
    };
    auto failure = [&](const am::Error& e) {
      code = static_cast<int>(app::error_exit_code(e));
      if (json) record("error", {{"error", error_value(e)}});
      print_error(e, verbose);
    };
    auto usage = [&] {
      failure(am::Error::make(am::Errc::invalid_argument, "Invalid find arguments").id("am.query.invalid_value"));
      code = 2;
    };
    if (find_all) {
      if (find_text->count() || (!find_root.empty() && !find_json_path.empty())) return usage();
      find_options.text = std::move(find_root);
      find_root.clear();
    } else if (find_root.empty()) {
      usage();
      if (!json) std::cerr << "Specify a library with am find <library> [expression], e.g. am find \"My library\" chair.\n";
      return;
    }
    const auto extra = find->remaining();
    if (!extra.empty()) {
      if (extra.size() != 1 || extra[0].size() < 2 || extra[0][0] != '-' || extra[0][1] == '-' || find_text->count() ||
          !find_options.text.empty() ||
          !find_json_path.empty()) {
        failure(am::Error::make(am::Errc::invalid_argument, "Unexpected find arguments").id("am.query.invalid_value"));
        code = 2;
        return;
      }
      find_options.text = extra.front();
    }
    if (find_all) {
      auto list = app::load_libraries(path(find_config));
      if (!list) return failure(list.error());
      for (const auto& warning : list->warnings) {
        print_error(warning, verbose);
        if (warning.message_id == "am.query.duplicate_library") std::cerr << warning.ctx.detail << '\n';
        code = static_cast<int>(app::ExitCode::partial);
      }
      find_options.libraries = std::move(list->entries);
    } else if (!also.empty()) {
      auto& refs = find_options.libraries.emplace();
      refs.push_back({{}, std::filesystem::absolute(path(find_root)).lexically_normal(), {}});
      for (const auto& item : also)
        refs.push_back({{}, std::filesystem::absolute(path(item)).lexically_normal(), {}});
    }
    const bool multi = find_options.libraries && find_options.libraries->size() > 1;
    if (multi && version < 4) version = 3;
    if (!find_json_path.empty()) {
      std::ifstream file;
      if (find_json_path != "-") file.open(path(find_json_path), std::ios::binary);
      auto& input = find_json_path == "-" ? std::cin : static_cast<std::istream&>(file);
      if (!input) {
        failure(am::Error::make(am::Errc::io_error, "Cannot read query").id("am.io_error"));
        return;
      }
      auto document = QueryJson::parse(input, nullptr, false);
      if (document.is_discarded()) {
        failure(am::Error::make(am::Errc::invalid_argument, "Invalid JSON").id("am.query.invalid_value"));
        return;
      }
      find_options.structure = std::move(document);
    }
    JobSignals signals;
    auto result = app::find_library(path(find_root), find_options, signals.token());
    if (!result) {
      // A valid query can fail later (e.g. a stale cursor). Its error uses the same stream version.
      namespace query = am::catalog::query;
      auto q = find_options.structure ? query::normalize(*find_options.structure) : query::parse(find_options.text);
      if (q) select_version(*q);
      failure(result.error());
      if (!json && result.error().message_id == "am.query.no_libraries") {
        if (find_options.libraries && find_options.libraries->empty())
          std::cerr << "Open a library in the app first or use am find <library> [expression], e.g. am find \"My library\" chair.\n";
        else
          std::cerr << "Check the library paths and make sure their drives are connected.\n";
      }
      if (result.error().message_id == "am.query.duplicate_library") std::cerr << result.error().ctx.detail << '\n';
      return;
    }
    select_version(result->at("query"));
    if (find_options.print) {
      if (json)
        record("query", *result);
      else
        std::cout << result->dump(2) << '\n';
      return;
    }
    if (multi) {
      const auto& libraries = result->at("libraries");
      if (json) record("header", {{"query", result->at("query")}, {"libraries", libraries}});
      for (const auto& lib : libraries) {
        if (lib.at("state") != "available") code = static_cast<int>(app::ExitCode::partial);
        if (!json) {
          std::cerr << lib.at("path") << " [" << lib.at("state").get<std::string>() << "]";
          if (lib.at("library_id").is_string()) std::cerr << " " << lib.at("library_id").get<std::string>();
          if (lib.at("message_id").is_string())
            std::cerr << " " << app::message_text(lib.at("message_id").get<std::string>());
          std::cerr << '\n';
        }
      }
    } else if (json)
      record("header", {{"query", result->at("query")}, {"index_generation", result->at("index_generation")}});
    if (result->contains("rows")) {
      if (!json) {
        if (multi) std::cout << app::message_text("am.query.library_column") << '\t';
        std::cout << app::message_text("am.query.table_header") << '\n';
      }
      auto cell = [](const QueryJson& value) -> std::string {
        if (value.is_null()) return "-";
        auto str = value.get<std::string>();
        return str.find_first_of("\t\n\r") == str.npos ? str : value.dump();
      };
      auto list_cell = [&](const QueryJson& values) {
        std::string text;
        for (const auto& value : values) {
          if (!text.empty()) text += ", ";
          text += cell(value);
        }
        return text;
      };
      for (const auto& row : result->at("rows")) {
        if (json)
          record("asset", row);
        else {
          if (multi) std::cout << cell(row.at("library_id")) << '\t';
          std::cout << cell(row.at("title")) << '\t' << list_cell(row.at("formats")) << '\t' << row.at("file_count")
                    << '\t' << cell(row.at("content_bytes")) << '\t' << list_cell(row.at("sources")) << '\t'
                    << row.at("created_at").get<std::string>() << '\n';
        }
      }
    }
    QueryJson summary{{"next_cursor", result->at("next_cursor")}};
    for (const auto* key : {"count", "facets"})
      if (result->contains(key)) summary[key] = result->at(key);
    if (json)
      record("summary", summary);
    else if (summary.size() > 1 || !summary.at("next_cursor").is_null())
      std::cout << summary.dump() << '\n';
  });
  std::string lookup_root, lookup_profile = "default", lookup_work;
  std::vector<std::string> lookup_paths;
  am::match::LookupRequest lookup_options;
  auto* lookup = cli.add_subcommand("lookup", "Check external files, archives and directories without importing them");
  lookup->add_option("library", lookup_root)->required();
  lookup->add_option("paths", lookup_paths)->required()->expected(-1);
  lookup->add_option("--mode", lookup_options.mode)->check(CLI::IsMember({"fast", "deep"}));
  lookup->add_option("--profile", lookup_profile);
  lookup->add_option("--work", lookup_work);
  lookup->add_option("--min-jaccard", lookup_options.matching.min_jaccard);
  lookup->add_option("--near-jaccard", lookup_options.matching.near_jaccard);
  lookup->add_option("--max-file-fanout", lookup_options.matching.max_file_fanout)->check(CLI::PositiveNumber);
  lookup->add_option("--max-object-hash-bytes", lookup_options.max_object_hash_bytes)->check(CLI::NonNegativeNumber);
  lookup->add_flag("--include-weak", lookup_options.matching.include_weak);
  lookup->add_option("--max-hamming-identical", lookup_options.matching.identical_max)->check(CLI::Range(0, 64));
  lookup->add_option("--max-hamming-similar", lookup_options.matching.similar_max)->check(CLI::Range(0, 64));
  lookup->add_option("--max-image-bytes", lookup_options.image_limits.max_bytes)->check(CLI::NonNegativeNumber);
  lookup->add_option("--max-image-pixels", lookup_options.image_limits.max_pixels)->check(CLI::NonNegativeNumber);
  presentation(lookup, true);
  lookup->callback([&] {
    selected_command = "lookup";
    JobSignals signals;
    lookup_options.matching.stop = signals.token();
    auto operation = [&]() -> am::Result<app::AssetOutcome> {
      auto profile = app::load_import_profile(lookup_profile);
      if (!profile) return profile.error();
      lookup_options.scan.profile = std::move(*profile);
      for (const auto& input : lookup_paths) lookup_options.scan.roots.push_back(path(input));
      if (!lookup_work.empty()) lookup_options.work = path(lookup_work);
      std::string current;
      std::uint64_t emitted = 0;
      std::cerr << app::message_text("am.lookup.scanning") << '\n';
      return app::lookup_library(
          path(lookup_root), lookup_options, [&](const am::match::Json& row) -> am::Result<void> {
            if (json) {
              std::cout << row << '\n';
              if (row["type"] != "match" || ++emitted % 100 == 0) std::cout.flush();
            } else if (row["type"] == "object") {
              current.clear();
              for (const auto& source : row["paths"]) {
                if (!current.empty()) current += ", ";
                current += source["path"].get<std::string>();
              }
            } else if (row["type"] == "match") {
              std::string evidence;
              for (const auto& item : row["evidence"]) {
                if (!evidence.empty()) evidence += ", ";
                evidence += item["kind"].get<std::string>();
                evidence += item["exact"].get<bool>() ? " (exact)" : " (heuristic)";
                if (item["method"] == "image_phash")
                  evidence += " " + std::string(app::message_text("am.features.visual_hint"));
                if (item.contains("score")) evidence += " score=" + item["score"].dump();
              }
              print_restore_rows({"Object", "Asset", "Evidence"},
                                 {{current, row["asset"]["asset"].get<std::string>(), evidence}}, {}, true);
            } else if (row["type"] == "object_summary") {
              const auto status = row["result"].get<std::string>();
              const auto result = status == "found_exact"            ? app::message_text("am.lookup.found_exact")
                                  : status == "found_heuristic_only" ? app::message_text("am.lookup.heuristic_only")
                                                                     : app::message_text("am.lookup.not_found");
              print_restore_rows(
                  {"Object", "Result", "Completeness", "Matches"},
                  {{current, std::string(result), row["completeness"].get<std::string>(), row["matches"].dump()}}, {},
                  true);
              if (!row["reasons"].empty()) std::cout << "Incomplete search reasons: " << row["reasons"] << '\n';
              std::cout.flush();
            } else
              std::cout << "Objects: " << row["objects"] << "; exact: " << row["found_exact"]
                        << "; heuristic only: " << row["found_heuristic_only"] << "; not found: " << row["not_found"]
                        << '\n';
            if (!std::cout)
              return am::Error::make(am::Errc::io_error, "Output stream failed").id("am.match.output_failed");
            return {};
          });
    };
    auto result = operation();
    std::cout.flush();
    if (!result) {
      const auto& e = result.error();
      code = e.code == am::Errc::cancelled ? 3 : e.code == am::Errc::invalid_argument ? 2 : 4;
      print_error(e, verbose);
      if (json) std::cout << Json{{"command", "lookup"}, {"error", error_value(e)}} << '\n';
    } else
      code = 0;
  });
  std::string dedup_root, dedup_mode = "fast", dedup_output, dedup_groups = "set_equal,set_near,same_input";
  app::DedupOptions dedup_options;
  std::size_t dedup_page_size = 100;  // Hypothesis: presentation batch, configurable.
  auto* dedup = cli.add_subcommand("dedup", "Find library matches without changing the library");
  dedup->require_subcommand(1);
  auto* dedup_run = dedup->add_subcommand("run", "Stream matching pairs, groups and a summary");
  dedup_run->add_option("library", dedup_root)->required();
  dedup_run->add_option("--mode", dedup_mode)->check(CLI::IsMember({"fast", "deep"}));
  dedup_run->add_option("--min-jaccard", dedup_options.matching.min_jaccard);
  dedup_run->add_option("--near-jaccard", dedup_options.matching.near_jaccard);
  dedup_run->add_option("--max-hamming-identical", dedup_options.matching.identical_max)->check(CLI::Range(0, 64));
  dedup_run->add_option("--max-hamming-similar", dedup_options.matching.similar_max)->check(CLI::Range(0, 64));
  dedup_run->add_option("--max-file-fanout", dedup_options.matching.max_file_fanout)->check(CLI::PositiveNumber);
  dedup_run->add_option("--group-by", dedup_groups);
  dedup_run->add_option("--page-size", dedup_page_size)->check(CLI::PositiveNumber);
  dedup_run->add_flag("--include-weak", dedup_options.matching.include_weak);
  dedup_run->add_flag("--hide-decided", dedup_options.matching.hide_decided);
  auto* dedup_out = dedup_run->add_option("--out", dedup_output);
  presentation(dedup_run, true);
  auto execute_dedup = [&] {
    selected_command = dedup_options.review_name.empty() && dedup_options.review_id.empty() ? "dedup run" : "dedup review resume";
    dedup_options.matching.deep = dedup_mode == "deep";
    JobSignals signals;
    dedup_options.matching.stop = signals.token();
    dedup_options.matching.group_by.clear();
    std::size_t start = 0;
    for (;;) {
      const auto end = dedup_groups.find(',', start);
      dedup_options.matching.group_by.insert(dedup_groups.substr(start, end == std::string::npos ? end : end - start));
      if (end == std::string::npos) break;
      start = end + 1;
    }
    if (dedup_out->count()) dedup_options.output = path(dedup_output);
    std::uint64_t emitted_records = 0;
    std::vector<std::vector<std::string>> page;
    auto flush = [&] {
      if (!page.empty()) {
        print_restore_rows({"Asset A", "Asset B", "Evidence", "Verdict"}, page, {}, true);
        page.clear();
      }
      std::cout.flush();
    };
    dedup_options.matching.progress = [&](std::uint64_t done, std::uint64_t total) {
      if (done % dedup_page_size == 0 || done == total)
        std::cerr << app::message_text("am.match.progress") << " " << done << "/" << total << '\n';
    };
    auto result =
        app::dedup_library(path(dedup_root), dedup_options, [&](const am::match::Json& row) -> am::Result<void> {
          if (json) {
            std::cout << row << '\n';
            if (row["type"] != "pair" || ++emitted_records % dedup_page_size == 0) std::cout.flush();
          } else if (row["type"] == "pair") {
            std::string evidence;
            for (const auto& e : row["evidence"]) {
              if (!evidence.empty()) evidence += ", ";
              evidence += e["kind"].get<std::string>() + (e["exact"].get<bool>() ? " (exact)" : " (heuristic)");
              if (e.contains("score")) evidence += " score=" + e["score"].dump();
              if (e["details"].contains("shared_files"))
                evidence += " files=" + e["details"]["shared_files"].dump() +
                            " bytes=" + e["details"]["shared_bytes"].get<std::string>();
            }
            std::string verdict;
            if (row.contains("verdict")) verdict = row["verdict"]["kind"].get<std::string>() + " (" + row["verdict"]["state"].get<std::string>() + ")";
            page.push_back({row["a"]["asset"], row["b"]["asset"], evidence, verdict});
            if (page.size() == dedup_page_size) flush();
          } else {
            flush();
            if (row["type"] == "group") {
              std::cout << "Group " << row["id"].get<std::string>() << ": " << row["assets"].size() << " assets\n";
              std::cout << "  Assets:";
              for (const auto& member : row["assets"]) std::cout << ' ' << member.get_ref<const std::string&>();
              std::cout << "\n  Edges:";
              for (const auto& edge : row["edges"]) std::cout << ' ' << edge.get_ref<const std::string&>();
              std::cout << '\n';
            } else {
              std::cout << app::message_text("am.match.summary") << ": " << row["pairs"] << " pairs, " << row["groups"]
                        << " groups\n";
              std::cout << app::message_text("am.match.parameters") << ": min-jaccard=" << row["params"]["min_jaccard"]
                        << ", near-jaccard=" << row["params"]["near_jaccard"]
                        << ", max-file-fanout=" << row["params"]["max_file_fanout"] << '\n';
              std::cout << "Suppressed keys: " << row["fanout_skipped"]
                        << "\nExcluded assets: " << row["completeness"]["assets_excluded"] << '\n';
            }
          }
          if (!std::cout)
            return am::Error::make(am::Errc::io_error, "Output stream failed").id("am.match.output_failed");
          return {};
        });
    flush();
    if (!result) {
      code = result.error().code == am::Errc::cancelled ? 3 : result.error().code == am::Errc::invalid_argument ? 2 : 4;
      print_error(result.error(), verbose);
      if (result.error().message_id == "am.match.group_kind_invalid" || result.error().message_id == "am.dedup.review_name_ambiguous")
        std::cerr << result.error().ctx.detail << '\n';
      if (json) std::cout << Json{{"command", selected_command}, {"error", error_value(result.error())}} << '\n';
    } else {
      code = 0;
      for (const auto& diagnostic : result->diagnostics) print_error(diagnostic, verbose);
    }
  };
  dedup_run->callback(execute_dedup);
  auto render_relation_outcome = [&](const std::string& command, am::Result<app::AssetOutcome> result) {
    const bool usage = !result && result.error().code == am::Errc::invalid_argument;
    std::string detail;
    if (!result && (result.error().message_id == "am.dedup.review_name_ambiguous" ||
                    result.error().message_id == "am.cli.confirmation_required"))
      detail = result.error().ctx.detail;
    render(command, std::move(result));
    if (usage) code = 2;
    if (!detail.empty()) std::cerr << detail << '\n';
  };
  auto* reviews = dedup->add_subcommand("review", "Save and resume duplicate review");
  reviews->require_subcommand(1);
  struct ReviewArguments {
    std::string root, groups = "set_equal,set_near,same_input", mode = "fast";
    std::vector<std::string> cursor;
    am::match::ReviewOptions options;
  };
  std::map<std::string, ReviewArguments> review_arguments;
  for (const auto* action : {"save", "list", "delete"}) {
    auto& args = review_arguments[action];
    args.options.action = action;
    auto* command = reviews->add_subcommand(action);
    command->add_option("library", args.root)->required();
    if (std::string_view(action) != "list") {
      auto* name = command->add_option("--name", args.options.name);
      if (std::string_view(action) == "save") {
        name->required();
        command->add_option("--mode", args.mode)->check(CLI::IsMember({"fast", "deep"}));
        command->add_option("--min-jaccard", args.options.matching.min_jaccard);
        command->add_option("--near-jaccard", args.options.matching.near_jaccard);
        command->add_option("--max-hamming-identical", args.options.matching.identical_max)->check(CLI::Range(0, 64));
        command->add_option("--max-hamming-similar", args.options.matching.similar_max)->check(CLI::Range(0, 64));
        command->add_option("--max-file-fanout", args.options.matching.max_file_fanout)->check(CLI::PositiveNumber);
        command->add_option("--group-by", args.groups);
        command->add_flag("--include-weak", args.options.matching.include_weak);
        command->add_flag("--hide-decided", args.options.matching.hide_decided);
        command->add_option("--cursor", args.cursor)->expected(2);
      } else {
        auto* id = command->add_option("--id", args.options.id);
        id->excludes(name);
        name->excludes(id);
      }
    }
    presentation(command, std::string_view(action) == "list");
    command->callback([&, action] {
      auto& a = review_arguments[action];
      selected_command = "dedup review " + std::string(action);
      a.options.matching.deep = a.mode == "deep";
      a.options.matching.group_by.clear();
      std::istringstream group_values(a.groups);
      std::string item;
      while (std::getline(group_values, item, ',')) a.options.matching.group_by.insert(item);
      if (!a.cursor.empty()) a.options.cursor = std::array<std::string, 2>{a.cursor[0], a.cursor[1]};
      std::vector<std::vector<std::string>> page;
      auto flush = [&] {
        if (!page.empty()) print_restore_rows({"Review ID", "Name", "Cursor", "Index changed"}, page, {}, true);
        page.clear();
      };
      auto result = app::review_library(path(a.root), a.options, [&](const am::match::Json& row) -> am::Result<void> {
        if (json)
          std::cout << row << '\n';
        else {
          page.push_back({row["review_id"], row["name"].is_null() ? "" : row["name"].get<std::string>(),
                          row["cursor"].dump(), row["index_changed"].dump()});
          if (page.size() == dedup_page_size) flush();
        }
        return std::cout ? am::Result<void>{}
                         : am::Error::make(am::Errc::io_error, "Output failed").id("am.match.output_failed");
      });
      flush();
      if (std::string_view(action) != "list" || !result)
        render_relation_outcome(selected_command, std::move(result));
      else {
        code = 0;
        for (const auto& warning : result->diagnostics) print_error(warning, verbose);
      }
    });
  }
  auto* resume_review = reviews->add_subcommand("resume");
  resume_review->add_option("library", dedup_root)->required();
  auto* resume_name = resume_review->add_option("--name", dedup_options.review_name);
  auto* resume_id = resume_review->add_option("--id", dedup_options.review_id);
  resume_name->excludes(resume_id);
  resume_id->excludes(resume_name);
  resume_review->add_option("--page-size", dedup_page_size)->check(CLI::PositiveNumber);
  presentation(resume_review, true);
  resume_review->callback([&] {
    if (dedup_options.review_name.empty() && dedup_options.review_id.empty()) {
      render_relation_outcome("dedup review resume",
                              am::Error::make(am::Errc::invalid_argument, "Review selector required")
                                  .id("am.dedup.review_selector_invalid"));
      return;
    }
    execute_dedup();
  });
  struct RelationArguments {
    std::string root, source, output;
    std::vector<std::string> pairs;
    std::string note;
    am::match::RelationsOptions options;
    CLI::Option* note_option = nullptr;
  };
  std::map<std::string, RelationArguments> relation_arguments;
  auto* relations_command = cli.add_subcommand("relations", "Manage library pair verdicts");
  relations_command->require_subcommand(1);
  for (const auto* action : {"set", "clear", "list", "export", "import"}) {
    auto& args = relation_arguments[action];
    args.options.action = action;
    auto* command = relations_command->add_subcommand(action);
    command->add_option("library", args.root)->required();
    const std::string verb(action);
    if (verb == "set" || verb == "clear") {
      auto* pair_option = command->add_option("--pair", args.pairs)->type_size(2)->expected(1, -1);
      command->add_flag("--yes", args.options.confirmed);
      if (verb == "set") {
        command->add_option("--kind", args.options.kind)
            ->required()
            ->check(CLI::IsMember({"duplicate", "related", "not_duplicate", "deferred"}));
        auto* from = command->add_option("--from", args.source);
        from->excludes(pair_option);
        pair_option->excludes(from);
        command->add_option("--filter", args.options.filters)->needs(from);
        args.note_option = command->add_option("--note", args.note);
      } else
        pair_option->required();
    } else if (verb == "list") {
      command->add_option("--asset", args.options.asset);
      command->add_option("--kind", args.options.kind)
          ->check(CLI::IsMember({"duplicate", "related", "not_duplicate", "deferred"}));
      command->add_option("--state", args.options.state)
          ->check(CLI::IsMember({"current", "stale", "orphan", "superseded"}));
    } else if (verb == "export") {
      command->add_option("--out", args.output)->required();
      command->add_option("--asset", args.options.assets);
    } else {
      command->add_option("file", args.source)->required();
      command->add_flag("--replace-conflicts", args.options.replace_conflicts);
    }
    presentation(command, std::string_view(action) == "list");
    command->callback([&, action] {
      auto& a = relation_arguments[action];
      selected_command = "relations " + std::string(action);
      if (a.pairs.size() % 2) {
        render_relation_outcome(
            selected_command,
            am::Error::make(am::Errc::invalid_argument, "Pair requires two IDs").id("am.relations.pair_invalid"));
        return;
      }
      for (std::size_t i = 0; i < a.pairs.size(); i += 2) a.options.pairs.push_back({a.pairs[i], a.pairs[i + 1]});
      if (!a.source.empty()) a.options.source = path(a.source);
      if (a.note_option && a.note_option->count()) a.options.note = a.note;
      std::vector<std::vector<std::string>> page;
      auto flush = [&] {
        if (!page.empty())
          print_restore_rows({"Asset A", "Asset B", "Kind", "Saved revs", "Current revs", "State", "Note"}, page, {},
                             true);
        page.clear();
      };
      auto result = app::relations_library(
          path(a.root), a.options,
          [&](const am::match::Json& row) -> am::Result<void> {
            if (json)
              std::cout << row << '\n';
            else if (row.contains("state")) {
              page.push_back({row["a"]["asset"], row["b"]["asset"], row["kind"],
                              row["a"]["rev"].dump() + "/" + row["b"]["rev"].dump(),
                              row["current_revisions"]["a"].dump() + "/" + row["current_revisions"]["b"].dump(),
                              row["state"], row["note"].is_null() ? "" : row["note"].get<std::string>()});
              if (page.size() == dedup_page_size) flush();
            } else
              std::cout << row << '\n';
            return std::cout ? am::Result<void>{}
                             : am::Error::make(am::Errc::io_error, "Output failed").id("am.relations.output_failed");
          },
          a.output.empty() ? std::optional<std::filesystem::path>{} : path(a.output));
      flush();
      if (std::string_view(action) == "list" && result) {
        code = 0;
        for (const auto& warning : result->diagnostics) print_error(warning, verbose);
      } else
        render_relation_outcome(selected_command, std::move(result));
    });
  }
  struct JobControlArguments {
    std::string root;
    std::vector<std::string> ids;
  };
  std::map<std::string, JobControlArguments> jobs_controls;
  for (const auto* verb : {"pause", "resume", "cancel", "retry", "remove"}) {
    auto& args = jobs_controls[verb];
    auto* command = jobs->add_subcommand(verb, std::string_view(verb) == "remove"
        ? "Remove finished jobs and their children. Reusing a removed import plan can create duplicates."
        : std::string("Apply ") + verb + " to jobs at safe points");
    command->add_option("dir", args.root)->required();
    command->add_option("id", args.ids)->required()->expected(-1);
    presentation(command);
    command->callback([&, name = std::string(verb)] {
      const auto& selected = jobs_controls.at(name);
      render_jobs("jobs " + name, app::control_jobs(path(selected.root), name, selected.ids));
    });
  }
  std::string jobs_answer_root, jobs_answer_id, jobs_answer_option;
  auto* job_answer = jobs->add_subcommand("answer", "Answer a pending job decision");
  job_answer->add_option("dir", jobs_answer_root)->required();
  job_answer->add_option("id", jobs_answer_id)->required();
  job_answer->add_option("option", jobs_answer_option)->required();
  presentation(job_answer);
  job_answer->callback(
      [&] { render_jobs("jobs answer", app::answer_job(path(jobs_answer_root), jobs_answer_id, jobs_answer_option)); });
  std::string jobs_move_root, jobs_move_id, jobs_before;
  bool jobs_last = false;
  auto* job_move = jobs->add_subcommand("move", "Move a queued job within its queue group");
  job_move->add_option("dir", jobs_move_root)->required();
  job_move->add_option("id", jobs_move_id)->required();
  auto* before = job_move->add_option("--before", jobs_before);
  job_move->add_flag("--last", jobs_last);
  presentation(job_move);
  job_move->callback([&] {
    if ((before->count() != 0) == jobs_last)
      throw CLI::ValidationError("destination", std::string(app::message_text("am.jobs.destination_invalid")));
    render_jobs("jobs move", app::move_job(path(jobs_move_root), jobs_move_id,
                                           jobs_last ? std::nullopt : std::optional<std::string_view>(jobs_before)));
  });
  std::string jobs_probe_root, jobs_probe_fail;
  std::uint64_t jobs_probe_steps = 1;
  bool jobs_probe_ask = false;
  auto* job_probe = jobs->add_subcommand("enqueue-dev", "Enqueue a development probe")->group("Development");
  job_probe->add_option("dir", jobs_probe_root)->required();
  job_probe->add_option("--steps", jobs_probe_steps);
  job_probe->add_flag("--ask", jobs_probe_ask);
  auto* fail = job_probe->add_option("--fail", jobs_probe_fail);
  presentation(job_probe);
  job_probe->callback([&] {
    render_jobs("jobs enqueue-dev", app::enqueue_probe(path(jobs_probe_root), jobs_probe_steps, jobs_probe_ask,
                                                       fail->count() ? std::optional(jobs_probe_fail) : std::nullopt));
  });
  std::string media_path;
  auto* media = cli.add_subcommand("media", "Detect a local storage device and media class")->group("Development");
  media->add_option("path", media_path)->required();
  presentation(media);
  media->callback([&] { render_jobs("media", app::inspect_media(path(media_path))); });
  auto* export_assets_command = cli.add_subcommand("export", "Export assets or selected current files without replacing existing files");
  std::string export_library, export_target, export_name, export_conflict = "fail", export_verify = "quick";
  std::vector<std::string> export_assets, export_presets, export_files;
  bool export_enqueue = false;
  export_assets_command->add_option("library",export_library)->required();
  export_assets_command->add_option("asset-id",export_assets)->required()->expected(-1);
  export_assets_command->add_option("--to",export_target)->required();
  export_assets_command->add_option("--files",export_presets)->check(CLI::IsMember({"3d","3d_preview","slicer","all"}));
  export_assets_command->add_option("--file",export_files);
  auto* export_name_option = export_assets_command->add_option("--name",export_name);
  export_assets_command->add_option("--on-conflict",export_conflict)->check(CLI::IsMember({"fail","rename"}));
  export_assets_command->add_option("--verify",export_verify)->check(CLI::IsMember({"quick","full"}));
  export_assets_command->add_flag("--enqueue-only",export_enqueue);
  presentation(export_assets_command);
  export_assets_command->callback([&] {
    JobSignals signals;
    app::ExportOptions options;
    options.request.asset_ids = export_assets; options.request.target_dir = path(export_target);
    options.request.file_ids = export_files; options.enqueue_only = export_enqueue;
    for (const auto& value : export_presets) {
      const auto preset = am::exporting::parse_preset(value);
      if (!preset) { render("export",preset.error()); return; }
      options.request.presets.push_back(*preset);
    }
    if (export_name_option->count()) options.request.name = export_name;
    options.request.on_conflict = export_conflict == "fail" ? am::exporting::ConflictPolicy::fail : am::exporting::ConflictPolicy::rename;
    options.request.verify_full = export_verify == "full";
    options.jobs.on_event = print_job_event;
    auto result = app::export_assets(path(export_library),options,signals.token());
    const bool usage_error = !result && result.error().code == am::Errc::invalid_argument;
    render("export",std::move(result));
    if (usage_error) code = 2;
  });
  auto* import_command = cli.add_subcommand("import", "Scan sources and propose an editable import plan");
  import_command->require_subcommand(1);
  auto* import_scan = import_command->add_subcommand("scan", "Read sources without modifying them or creating assets");
  auto* import_run = import_command->add_subcommand("run", "Execute an edited import plan through durable jobs");
  std::string run_plan,run_library,run_profile="balanced";
  bool enqueue_only=false;
  unsigned run_parallel=0;
  import_run->add_option("--plan",run_plan)->required();
  import_run->add_option("--library",run_library)->required();
  import_run->add_flag("--enqueue-only",enqueue_only);
  import_run->add_option("--profile",run_profile)->check(CLI::IsMember({"economy","balanced","performance"}));
  auto* run_jobs_option=import_run->add_option("--jobs",run_parallel)->check(CLI::PositiveNumber);
  presentation(import_run);
  import_run->callback([&] {
    JobSignals signals;
    app::JobServiceOptions options;
    options.profile=run_profile=="economy" ? am::jobs::Profile::economy : run_profile=="performance" ? am::jobs::Profile::performance : am::jobs::Profile::balanced;
    if(run_jobs_option->count()) options.parallel_jobs=run_parallel;
    ImportConsole progress;
    options.on_event = [&](const am::jobs::JobEvent& event) { progress.print(event, json); };
    auto result=app::run_import(path(run_plan),path(run_library),enqueue_only,options,signals.token());
    if(!result) {
      const auto& error=result.error();
      code=error.code==am::Errc::cancelled ? 3 : error.code==am::Errc::invalid_argument ? 2 : 4;
      if(json) std::cout<<Json{{"command","import run"},{"error",error_value(error)}}.dump()<<'\n';
      print_error(error,verbose);
      return;
    }
    render("import run",std::move(result));
  });
  std::vector<std::string> import_sources;
  std::string import_profile = "default", import_library, import_plan;
  bool import_hash = false, import_skip = false, import_single = false;
  am::match::Options import_matching;
  double import_min_crc = 0.3, import_near_crc = 0.9;
  import_scan->add_option("--min-jaccard", import_matching.min_jaccard, "Minimum set Jaccard (hypothesis)");
  import_scan->add_option("--near-jaccard", import_matching.near_jaccard, "Near set Jaccard (hypothesis)");
  import_scan->add_option("--max-file-fanout", import_matching.max_file_fanout, "Maximum owners per key (hypothesis)");
  import_scan->add_option("--min-crc-overlap", import_min_crc, "Minimum weak CRC overlap (hypothesis)");
  import_scan->add_option("--near-crc-overlap", import_near_crc, "Near weak CRC overlap (hypothesis)");
  import_scan->add_option("paths", import_sources)->required()->expected(-1);
  import_scan->add_option("--profile", import_profile,
                          "default (one per root), telegram (fixed depth), folders (by content with extension "
                          "fallback, reports outside_files), or TOML file");
  auto* scan_library = import_scan->add_option("--library", import_library, "Match inputs against a read-only library");
  auto* scan_hash = import_scan->add_flag("--hash", import_hash, "Compute SHA-256 for source files");
  import_scan->add_flag("--skip-identical", import_skip, "Skip candidates with exact matches for every input object")
      ->needs(scan_hash);
  import_scan->add_flag("--single", import_single, "Combine remaining inputs; ready assets stay separate");
  import_scan->add_option("--plan", import_plan, "Publish a new import plan without replacing an existing file")
      ->required();
  presentation(import_scan);
  import_scan->callback([&] {
    JobSignals signals;
    app::ScanConfidence counts;
    auto run = [&]() -> am::Result<app::AssetOutcome> {
      auto profile = app::load_import_profile(import_profile);
      if (!profile) return profile.error();
      am::import::ScanRequest request;
      request.profile = std::move(*profile);
      for (const auto& source : import_sources) request.roots.push_back(path(source));
      request.matching = import_matching;
      request.min_crc_overlap = import_min_crc;
      request.near_crc_overlap = import_near_crc;
      request.stop = signals.token();
      request.hash_inputs = import_hash;
      request.skip_identical = import_skip;
      request.single_candidate = import_single;
      if (scan_library->count()) request.library = path(import_library);
      request.cancelled = [&] { return signals.token().stop_requested(); };
      std::cerr << app::message_text("am.import.scanning") << '\n';
      return app::scan_import(std::move(request), path(import_plan), &counts);
    };
    auto result = run();
    if (!result) {
      const auto& error = result.error();
      code = error.code == am::Errc::cancelled ? 3 : error.code == am::Errc::invalid_argument ? 2 : 4;
      if (json) std::cout << Json{{"command", "import scan"}, {"error", error_value(error)}}.dump() << '\n';
      print_error(error, verbose);
      return;
    }
    render("import scan", std::move(result));
    // Keep the existing stdout contract for machine readers and legacy profiles.
    auto& status = !json && counts.outside_files ? std::cout : std::cerr;
    status << app::message_text("am.import.scan_confidence") << ": high=" << counts.high
           << " medium=" << counts.medium << " low=" << counts.low;
    if (counts.outside_files) status << " outside_files=" << *counts.outside_files;
    status << '\n';
  });
  auto* analyze=cli.add_subcommand("analyze","Inspect sources without creating assets or modifying inputs");
  std::vector<std::string> analysis_sources;
  std::string analysis_level,analysis_profile="default",analysis_output,analysis_reuse;
  bool analysis_redact=false;
  analyze->add_option("paths",analysis_sources)->required()->expected(-1);
  analyze->add_option("--level",analysis_level)->required()->check(CLI::IsMember({"inventory","structure","deep"}));
  analyze->add_option("--out",analysis_output)->required();
  analyze->add_option("--profile",analysis_profile);
  analyze->add_option("--reuse",analysis_reuse);
  analyze->add_flag("--redact",analysis_redact);
  presentation(analyze);
  analyze->callback([&] {
    JobSignals signals;
    app::AnalyzeOptions options;
    options.profile = analysis_profile;
    for (const auto& source : analysis_sources) options.roots.push_back(path(source));
    using Level = am::import::ResearchLevel;
    options.level = analysis_level == "inventory" ? Level::inventory :
                    analysis_level == "structure" ? Level::structure : Level::deep;
    options.output = path(analysis_output);
    options.redact = analysis_redact;
    if (!analysis_reuse.empty()) options.reuse = path(analysis_reuse);
    std::cerr << app::message_text("am.analyze.scanning") << '\n';
    auto result = app::analyze_sources(options, signals.token());
    if(!result) {
      const auto& error=result.error();code=error.code==am::Errc::cancelled?3:error.code==am::Errc::invalid_argument?2:4;
      if(json)std::cout<<Json{{"command","analyze"},{"error",error_value(error)}}.dump()<<'\n';
      print_error(error,verbose);return;
    }
    render("analyze",std::move(result));
  });
  auto* diag=cli.add_subcommand("diag","Export local diagnostics without personal data");diag->require_subcommand(1);
  auto* export_command=diag->add_subcommand("export","Export redacted diagnostics as a ZIP");
  std::string diagnostic_output,diagnostic_logs,diagnostic_library,diagnostic_since;
  export_command->add_option("out.zip",diagnostic_output)->required();
  auto* diagnostic_source=export_command->add_option("--log-dir",diagnostic_logs,"Source log directory");
  auto* diagnostic_lib=export_command->add_option("--library",diagnostic_library,"Include a read-only library summary");
  auto* diagnostic_time=export_command->add_option("--since",diagnostic_since,"RFC3339 lower timestamp boundary");
  export_command->add_flag("--dry-run",diagnostic_dry_run,"Show entries and replacement counts without writing files");
  presentation(export_command);
  export_command->callback([&]{
    app::DiagnosticOptions options;options.output=path(diagnostic_output);options.dry_run=diagnostic_dry_run;
    if(diagnostic_source->count())options.log_directory=path(diagnostic_logs);else if(explicit_log_directory && !log_directory.empty())options.log_directory=path(log_directory);
    if(diagnostic_lib->count())options.library=path(diagnostic_library);
    if(diagnostic_time->count())options.since=diagnostic_since;
#ifdef AM_DIAGNOSTIC_CLI_TEST_HOOK
    install_diagnostic_cli_test_hook(options);
#endif
    auto result=app::export_diagnostics(options);
    if(!result){code=result.error().code==am::Errc::invalid_argument?2:4;if(json)std::cout<<Json{{"command","diag export"},{"error",error_value(result.error())}}.dump()<<'\n';print_error(result.error(),verbose);return;}
    Json value{{"command","diag export"},{"entries",result->entries},{"logs_available",result->logs_available},{"dry_run",diagnostic_dry_run},{"replacements",{{"path",result->path_replacements},{"name",result->name_replacements},{"user",result->user_replacements},{"host",result->host_replacements}}}};
    if (json) {
      if (!result->unavailable.empty()) {
        value["unavailable"] = Json::array();
        for (const auto& source : result->unavailable)
          value["unavailable"].push_back(
              {{"source_kind", source.source_kind}, {"name", source.name}, {"reason", source.reason}});
      }
      if (!result->warnings.empty()) {
        value["warnings"] = Json::array();
        for (const auto& warning : result->warnings) value["warnings"].push_back(error_value(warning));
      }
      std::cout << value.dump() << '\n';
    } else {
      std::cout << app::message_text("am.diag.exported") << ": " << value.dump() << '\n';
      if (!result->skipped_summary.empty()) std::cout << result->skipped_summary << '\n';
    }
    for (const auto& warning : result->warnings) print_error(warning, verbose);
    code=0;
  });
  auto* library = cli.add_subcommand("library", "Create a library or read its status");
  library->require_subcommand(1);
  auto* attention = cli.add_subcommand("attention", "Manage personal attention marks");
  attention->require_subcommand(1);
  struct MarkArguments {
    std::string root, note;
    am::metadata::AttentionRequest request;
    CLI::Option* note_option = nullptr;
  };
  std::map<std::string, MarkArguments> mark_arguments;
  for (const std::string action : {"set", "clear", "list"}) {
    auto& a = mark_arguments[action];
    a.request.action = action;
    auto* command = attention->add_subcommand(action);
    command->add_option("library", a.root, "Library directory")->required();
    command->add_option("ids", a.request.ids, "Asset IDs")->required(action != "list");
    if (action == "set") a.note_option = command->add_option("--note", a.note, "Single line, empty to remove");
    command->add_flag("--json", json, "Print a UTF-8 JSON object");
    command->callback([&, action] {
      JobSignals signals;
      if (a.note_option && a.note_option->count()) a.request.note = a.note;
      a.request.stop = signals.token();
      am::library::OpenOptions options;
      if (action == "list") options.mode = am::library::Mode::read_only;
      auto cat = am::catalog::Catalog::open(path(a.root), options);
      auto result = cat ? am::metadata::attention(*cat, a.request) : am::Result<am::metadata::Json>(cat.error());
      if (!result) {
        code = static_cast<int>(app::error_exit_code(result.error()));
        if (json) std::cout << Json{{"command", "attention " + action}, {"error", error_value(result.error())}} << '\n';
        print_error(result.error(), verbose);
      } else if (json) {
        std::cout << result->dump() << '\n';
      } else if (action == "list") {
        for (const auto& item : result->at("items")) {
          std::cout << item.at("asset_id").get<std::string>();
          if (!item.at("note").is_null()) std::cout << '\t' << item.at("note").get<std::string>();
          std::cout << '\n';
        }
      } else {
        std::cout << "Changed: " << result->at("changed") << '\n';
      }
    });
  }

  add_file_commands(*library,json,verbose,code,[](auto fn){ JobSignals signals; fn(signals.token()); });
  add_axis_commands(cli,json,verbose,code,[](auto fn){ JobSignals signals; fn(signals.token()); });
  // Backup results carry their notices in the document (error, warnings,
  // information); they are printed to stderr after the result is rendered.
  auto present_backup = [&](const std::string& display, am::Result<app::AssetOutcome> outcome) {
    if (!outcome) { render(display,std::move(outcome)); return; }
    // Legacy source-only losses already had a CLI representation. Keep
    // those bytes stable; mixed reports retain reasons for every loss.
    auto& document = outcome->value;
    if (document.value("verified",false)) {
      if (display == "library verify-backup" || display == "library backup")
        document.erase("damaged_assets");
      auto legacy = [](Json& rows) {
        for (auto& row : rows)
          if (row.value("reason","") == "source_damaged") row.erase("reason");
      };
      for (const auto* key : {"damaged_assets","skipped_damaged","assets"})
        if (document.contains(key) && document[key].is_array()) legacy(document[key]);
      if (document.contains("trial") && document["trial"].contains("skipped_known_source_damage"))
        legacy(document["trial"]["skipped_known_source_damage"]);
    }
    Json notices = Json::object();
    for (const auto* key : {"error","warnings","information"})
      if (outcome->value.contains(key)) notices[key] = outcome->value[key];
    render(display,std::move(outcome));
    auto diagnostic = [&](const Json& value) {
      std::cerr << app::message_text(value.value("message_id",std::string{}));
      if(value.contains("count"))std::cerr << ' ' << value["count"];
      std::cerr << '\n';
      if (verbose) std::cerr << value.dump() << '\n';
    };
    if (notices.contains("error")) diagnostic(notices["error"]);
    if (notices.contains("warnings")) for (const auto& warning : notices["warnings"]) diagnostic(warning);
    if (notices.contains("information")) for (const auto& item : notices["information"]) diagnostic(item);
  };
  // Restore plans can be large: the CLI calls the facade directly instead of the
  // command registry's string form (T-056). The registry string carried no
  // diagnostics (they are already in the document), so they are dropped here
  // to keep the output unchanged.
  auto render_restore = [&](const std::string& display, am::Result<app::AssetOutcome> outcome) {
    if (outcome) outcome->diagnostics.clear();
    present_backup(display,std::move(outcome));
  };
  auto render_backup = [&](const std::string& verb, const Json& arguments, std::stop_token stop) {
    auto display="library "+verb;std::replace(display.begin(),display.end(),'.',' ');
    am::automation::CommandRegistry registry;
    am::backup::CommonOptions common; common.stop = stop;
    const auto registered = app::register_backup_commands(registry,common);
    if (!registered) { render(display,registered.error()); return; }
    am::contracts::CommandInvocation invocation; invocation.args_json = arguments.dump();
    const auto commands = registry.all();
    const auto suffix = "." + verb;
    const auto command = std::find_if(commands.begin(),commands.end(),[&](const auto* item) { return item->id.ends_with(suffix); });
    if (command == commands.end()) { render(display,am::Error::make(am::Errc::invalid_argument,"Unknown backup command").id("am.backup.target_invalid")); return; }
    app::AssetOutcome outcome;
    {
      auto invoked = registry.invoke((*command)->id,invocation);
      if (!invoked) { render(display,invoked.error()); return; }
      outcome.value = Json::parse(*invoked);
    }
    outcome.status = static_cast<app::ExitCode>(outcome.value.at("exit_code").get<int>());
    outcome.value.erase("exit_code");
    present_backup(display,std::move(outcome));
  };
  std::string backup_root,backup_to,backup_verify_root,backup_level="content",backup_work,backup_restore_root,backup_restore_to;
  bool backup_no_trash=false,backup_verify_source=false,backup_allow_partial=false,backup_skip_damaged=false,backup_without_userdata=false,backup_enqueue_only=false;
  auto* backup_command=library->add_subcommand("backup","Create a complete, verified library backup");
  backup_command->add_option("library",backup_root)->required(); backup_command->add_option("--to",backup_to)->required();
  backup_command->add_flag("--no-trash",backup_no_trash);backup_command->add_flag("--verify-source",backup_verify_source,"Verify source streams while preserving damaged bytes");
  backup_command->add_flag("--enqueue-only",backup_enqueue_only,"Queue library.backup without starting it");
  presentation(backup_command);
  backup_command->callback([&]{JobSignals signals;render_backup("backup",Json{{"library",backup_root},{"to",backup_to},{"no_trash",backup_no_trash},{"verify_source",backup_verify_source},{"enqueue_only",backup_enqueue_only}},signals.token());});
  auto* schedule=library->add_subcommand("backup-schedule","Configure backups checked by jobs run; no background scheduler");
  schedule->require_subcommand(1);
  std::string schedule_set_root,schedule_show_root,schedule_clear_root,schedule_to,schedule_every;
  bool schedule_no_trash=false,schedule_verify_source=false;
  auto* schedule_set=schedule->add_subcommand("set","Set the library-local backup schedule");
  schedule_set->add_option("library",schedule_set_root)->required();schedule_set->add_option("--to",schedule_to)->required();
  schedule_set->add_option("--every",schedule_every,"Whole hours (Nh) or days (Nd), at least one hour")->required();
  schedule_set->add_flag("--no-trash",schedule_no_trash);schedule_set->add_flag("--verify-source",schedule_verify_source);presentation(schedule_set);
  schedule_set->callback([&]{JobSignals signals;render_backup("backup-schedule.set",Json{{"library",schedule_set_root},{"to",schedule_to},{"every",schedule_every},{"no_trash",schedule_no_trash},{"verify_source",schedule_verify_source}},signals.token());});
  auto* schedule_show=schedule->add_subcommand("show","Show the schedule; it runs only while jobs run is active");
  schedule_show->add_option("library",schedule_show_root)->required();presentation(schedule_show);
  schedule_show->callback([&]{render_backup("backup-schedule.show",Json{{"library",schedule_show_root}},{});});
  auto* schedule_clear=schedule->add_subcommand("clear","Remove the library-local backup schedule");
  schedule_clear->add_option("library",schedule_clear_root)->required();presentation(schedule_clear);
  schedule_clear->callback([&]{render_backup("backup-schedule.clear",Json{{"library",schedule_clear_root}},{});});
  auto* backup_check=library->add_subcommand("verify-backup","Check a backup without changing its files");
  backup_check->add_option("backup",backup_verify_root)->required();backup_check->add_option("--level",backup_level)->check(CLI::IsMember({"copied","structure","content","trial"}));
  backup_check->add_option("--work",backup_work);presentation(backup_check);
  backup_check->callback([&]{JobSignals signals;render_backup("verify-backup",Json{{"backup",backup_verify_root},{"level",backup_level},{"work",backup_work}},signals.token());});
  auto* backup_restore=library->add_subcommand("restore-backup","Restore a backup into a new or empty directory");
  backup_restore->add_option("backup",backup_restore_root)->required();backup_restore->add_option("--to",backup_restore_to)->required();backup_restore->add_flag("--allow-partial",backup_allow_partial);backup_restore->add_flag("--skip-damaged",backup_skip_damaged,"Skip listed assets that failed verification");
  backup_restore->add_flag("--without-userdata",backup_without_userdata,"Start with empty user data only if the backup database is damaged");
  presentation(backup_restore);
  backup_restore->callback([&] {
    JobSignals signals;
    if (!json) {
      const auto folders = am::backup::possible_restore_folders(path(backup_restore_to), signals.token());
      for (const auto& folder : folders) {
        const auto bytes = folder.path.generic_u8string();
        std::cerr << "Warning: Possible folder from an interrupted restore: "
                  << std::string(bytes.begin(), bytes.end()) << " (modified " << folder.modified_utc << ")\n";
      }
      if (!folders.empty())
        std::cerr << "Before deleting any of these folders yourself, make sure no other restore is running.\n";
    }
    render_backup("restore-backup", Json{{"backup",backup_restore_root},{"to",backup_restore_to},
        {"allow_partial",backup_allow_partial},{"skip_damaged",backup_skip_damaged},
        {"without_userdata",backup_without_userdata}}, signals.token());
  });
  std::string selected_backup,selected_into,selected_conflict,userdata_backup,userdata_into,userdata_conflict;
  std::vector<std::string> selected_ids,userdata_tables;
  bool selected_all=false,selected_yes=false,selected_userdata=false,selected_foreign=false,selected_dry=false;
  bool userdata_yes=false,userdata_foreign=false,userdata_dry=false;
  auto* selected=library->add_subcommand("restore-assets","Restore selected assets; replacing requires --yes");
  selected->add_option("backup",selected_backup)->required();selected->add_option("--into",selected_into)->required();
  auto* ids_option=selected->add_option("asset-id",selected_ids);
  auto* all_option=selected->add_flag("--all",selected_all);ids_option->excludes(all_option);
  selected->add_option("--on-conflict",selected_conflict)->check(CLI::IsMember({"skip","replace","copy"}));
  selected->add_flag("--yes",selected_yes);selected->add_flag("--with-userdata",selected_userdata);
  selected->add_flag("--allow-other-library",selected_foreign);selected->add_flag("--dry-run",selected_dry);presentation(selected);
  selected->callback([&]{
    if(!selected_all && selected_ids.empty())throw CLI::ValidationError("asset-id","Choose asset IDs or --all");
    JobSignals signals;am::backup::RestoreAssetsOptions o;o.stop=signals.token();
    o.asset_ids=selected_ids;o.all=selected_all;o.on_conflict=selected_conflict;o.yes=selected_yes;
    o.with_userdata=selected_userdata;o.allow_other_library=selected_foreign;o.dry_run=selected_dry;
    render_restore("library restore-assets",app::restore_backup_assets(path(selected_backup),path(selected_into),o));
  });
  auto* userdata_restore=library->add_subcommand("restore-userdata","Merge user data without deleting target-only rows");
  userdata_restore->add_option("backup",userdata_backup)->required();userdata_restore->add_option("--into",userdata_into)->required();
  userdata_restore->add_option("--table",userdata_tables);userdata_restore->add_option("--on-conflict",userdata_conflict)->check(CLI::IsMember({"keep","backup"}));
  userdata_restore->add_flag("--yes",userdata_yes);userdata_restore->add_flag("--allow-other-library",userdata_foreign);
  userdata_restore->add_flag("--dry-run",userdata_dry);presentation(userdata_restore);
  userdata_restore->callback([&]{
    JobSignals signals;am::backup::RestoreUserdataOptions o;o.stop=signals.token();
    o.tables=userdata_tables;o.on_conflict=userdata_conflict;o.yes=userdata_yes;o.allow_other_library=userdata_foreign;o.dry_run=userdata_dry;
    render_restore("library restore-userdata",app::restore_backup_userdata(path(userdata_backup),path(userdata_into),o));
  });

  std::string library_root, library_name, library_info_root;
  auto* library_init = library->add_subcommand("init", "Initialize a new or empty library directory");
  library_init->add_option("dir", library_root)->required();
  library_init->add_option("--name", library_name, "Library name");
  presentation(library_init);
  library_init->callback([&] { render("library init", app::init_library(path(library_root), library_name)); });
  auto* rename_library = library->add_subcommand("rename", "Change the library name");
  rename_library->add_option("dir", library_root)->required();
  rename_library->add_option("--name", library_name)->required();
  presentation(rename_library);
  rename_library->callback([&] { render("library rename", app::rename_library(path(library_root), library_name)); });
  auto* library_info = library->add_subcommand("info", "Read library status without changing library data");
  library_info->add_option("dir", library_info_root)->required();
  presentation(library_info);
  library_info->callback([&] { render("library info", app::inspect_library(path(library_info_root))); });

  std::string show_root;
  std::vector<std::string> show_ids;
  auto* library_show = library->add_subcommand("show", "Read catalog details in request order");
  library_show->add_option("library", show_root)->required();
  library_show->add_option("asset_id", show_ids)->required();
  library_show->add_flag("--json", json, "Print UTF-8 JSON Lines");
  library_show->callback([&] {
    using Doc = app::CatalogSession::Document;
    const auto record = [](Doc value) {
      value["format"] = "am-asset-view";
      value["version"] = 1;
      std::cout << value.dump() << '\n';
    };
    const auto show_error = [&](const am::Error& error) {
      code = static_cast<int>(app::error_exit_code(error));
      if (json) record({{"type", "error"}, {"error", error_value(error)}});
      print_error(error, verbose);
    };
    JobSignals signals;
    auto session = app::CatalogSession::open(path(show_root), {}, signals.token());
    if (!session) return show_error(session.error());
    auto view = session->view(show_ids, signals.token());
    if (!view) return show_error(view.error());
    if (json) record({{"type", "header"}, {"library_id", view->at("library_id")},
                      {"index_generation", view->at("index_generation")}});
    std::size_t found = 0;
    for (auto& row : view->at("rows")) {
      if (row.at("type") == "asset") ++found;
      if (json)
        record(std::move(row));
      else
        std::cout << row.dump(2) << '\n';
    }
    if (json) record({{"type", "summary"}, {"requested", show_ids.size()}, {"found", found},
                      {"not_found", show_ids.size() - found}});
    code = 0;
  });

  std::string thumbnail_root, thumbnail_id, thumbnail_out;
  int thumbnail_size = 0;
  auto* thumbnail = cli.add_subcommand("thumbnail", "Read or generate a catalog thumbnail");
  thumbnail->add_option("library", thumbnail_root)->required();
  thumbnail->add_option("asset_id", thumbnail_id)->required();
  thumbnail->add_option("--size", thumbnail_size, "Long edge in pixels (256 or 512)")->required();
  thumbnail->add_option("--out", thumbnail_out, "New WebP file outside the library");
  presentation(thumbnail);
  thumbnail->callback([&] {
    JobSignals signals;
    render("thumbnail", app::thumbnail_library(path(thumbnail_root), thumbnail_id, thumbnail_size,
                                                path(thumbnail_out), signals.token()));
  });
  std::string library_rebuild_root, library_list_root; bool library_list_trash = false;
  auto* library_rebuild = library->add_subcommand("rebuild", "Rebuild the index from asset and trash ZIPs");
  library_rebuild->add_option("dir", library_rebuild_root)->required();
  presentation(library_rebuild);
  library_rebuild->callback([&] { render("library rebuild", app::rebuild_library(path(library_rebuild_root))); });
  auto* library_list = library->add_subcommand("list", "List indexed assets without changing library data");
  library_list->add_option("dir", library_list_root)->required();
  library_list->add_flag("--trash", library_list_trash, "Include indexed assets from trash");
  presentation(library_list);
  library_list->callback([&] { render("library list", app::list_library(path(library_list_root),library_list_trash)); });
  std::string library_sync_root;
  bool library_sync_full = false;
  auto* library_sync =
      library->add_subcommand("sync", "Update the index from changed ZIP files and mark absent assets");
  library_sync->add_option("dir", library_sync_root)->required();
  library_sync->add_flag("--full", library_sync_full, "Read every candidate, including files with unchanged stat");
  presentation(library_sync);
  library_sync->callback(
      [&] { render("library sync", app::sync_library(path(library_sync_root), library_sync_full)); });
  std::string trash_root, restore_root, purge_root;
  std::vector<std::string> trash_ids, restore_ids, purge_ids;
  bool purge_all = false, purge_yes = false;
  auto* trash = library->add_subcommand("trash", "Move assets to the library trash without changing ZIP bytes");
  trash->add_option("dir", trash_root)->required();
  auto* trash_selection = trash->add_option("asset-id", trash_ids)->required()->expected(-1);
  std::string trash_file;
  bool trash_enqueue = false;
  trash->add_option("--ids-from", trash_file)
      ->check(CLI::ExistingFile)
      ->each([trash_selection](const std::string&) { trash_selection->required(false); })
      ->trigger_on_parse();
  trash->add_flag("--enqueue", trash_enqueue);
  presentation(trash);
  trash->callback([&] {
    if (!trash_file.empty() || trash_enqueue) {
      JobSignals signals;
      return bulk_lifecycle(trash_root, "trash", trash_ids, trash_file, trash_enqueue, false, false, json, code,
                            signals.token());
    }
    render("library trash", app::trash_library(path(trash_root), trash_ids));
  });
  auto* restore = library->add_subcommand("restore", "Restore assets from the library trash");
  restore->add_option("dir", restore_root)->required();
  auto* restore_selection = restore->add_option("asset-id", restore_ids)->required()->expected(-1);
  std::string restore_file;
  bool restore_enqueue = false;
  restore->add_option("--ids-from", restore_file)
      ->check(CLI::ExistingFile)
      ->each([restore_selection](const std::string&) { restore_selection->required(false); })
      ->trigger_on_parse();
  restore->add_flag("--enqueue", restore_enqueue);
  presentation(restore);
  restore->callback([&] {
    if (!restore_file.empty() || restore_enqueue) {
      JobSignals signals;
      return bulk_lifecycle(restore_root, "restore", restore_ids, restore_file, restore_enqueue, false, false, json,
                            code, signals.token());
    }
    render("library restore", app::restore_library(path(restore_root), restore_ids));
  });
  auto* purge = library->add_subcommand("purge", "Permanently delete assets from trash; requires --yes");
  purge->add_option("dir", purge_root)->required();
  auto* purge_selection = purge->add_option("asset-id", purge_ids)->expected(-1);
  purge->add_flag("--all", purge_all, "Select every correctly named regular ZIP in trash")->excludes(purge_selection);
  purge->add_flag("--yes", purge_yes, "Confirm permanent deletion");
  std::string purge_file;
  bool purge_enqueue = false;
  purge->add_option("--ids-from", purge_file)->check(CLI::ExistingFile);
  purge->add_flag("--enqueue", purge_enqueue);
  presentation(purge);
  purge->callback([&] {
    if (!purge_file.empty() || purge_enqueue) {
      JobSignals signals;
      return bulk_lifecycle(purge_root, "purge", purge_ids, purge_file, purge_enqueue, purge_yes, purge_all, json, code,
                            signals.token());
    }
    render("library purge", app::purge_library(path(purge_root), purge_ids, purge_all, purge_yes));
  });
  std::string add_ready_root, add_ready_replace;
  std::vector<std::string> add_ready_sources;
  auto* add_ready = library->add_subcommand("add-ready", "Import complete asset ZIPs without changing their bytes");
  add_ready->add_option("dir", add_ready_root)->required();
  add_ready->add_option("zip", add_ready_sources)->required()->expected(-1);
  auto* replace_ready =
      add_ready->add_option("--replace", add_ready_replace, "Expected current manifest SHA-256; exactly one source");
  presentation(add_ready);
  add_ready->callback([&] {
    std::vector<std::filesystem::path> sources;
    for (const auto& s : add_ready_sources) sources.push_back(path(s));
    render("library add-ready",
           app::add_ready_library(path(add_ready_root), sources,
                                  replace_ready->count() ? std::optional(add_ready_replace) : std::nullopt, verbose));
  });
  std::string copy_root, copy_id;
  std::string log_root, log_asset, log_job; std::int64_t log_after=0; int log_limit=100;
  auto* library_log=library->add_subcommand("log","Read the library operation log");
  library_log->add_option("dir",log_root)->required();
  auto* log_asset_option=library_log->add_option("--asset",log_asset);
  auto* log_job_option=library_log->add_option("--job",log_job);
  auto* log_after_option=library_log->add_option("--after",log_after);
  library_log->add_option("--limit",log_limit)->check(CLI::Range(1,1000));
  presentation(library_log);
  library_log->callback([&] {
    selected_command="library log"; am::db::LogQuery query; query.limit=static_cast<std::size_t>(log_limit);
    if(log_asset_option->count()) query.asset_id=log_asset;
    if(log_job_option->count()) query.job_id=log_job;
    if(log_after_option->count()) query.after_seq=log_after;
    auto result=app::library_log(path(log_root),query);
    if(!result) { render("library log",result.error()); return; }
    if(json) std::cout << result->json << '\n';
    else for(const auto& entry:result->entries) {
      std::cout << entry.seq << ' ' << entry.at << ' ' << app::message_text(entry.code) << '\n';
      if(verbose) std::cout << entry.message << ' ' << entry.detail_json.value_or("null") << '\n';
    }
    for(const auto& diagnostic:result->diagnostics) print_error(diagnostic,verbose);
  });
  std::string library_verify_root; bool library_verify_full = false, library_verify_no_trash = false, library_verify_enqueue = false;
  auto* library_verify = library->add_subcommand("verify", "Check library databases and ZIPs; record detected corruption in the index");
  library_verify->add_option("dir",library_verify_root)->required();
  library_verify->add_flag("--full",library_verify_full,"Read and verify every payload stream");
  library_verify->add_flag("--no-trash",library_verify_no_trash,"Exclude assets in trash");
  library_verify->add_flag("--enqueue",library_verify_enqueue,"Enqueue verification as a persistent background job");
  presentation(library_verify);
  library_verify->callback([&] { if(library_verify_enqueue)render_jobs("library verify",app::enqueue_verify(path(library_verify_root),library_verify_full,!library_verify_no_trash));else render("library verify",app::verify_library(path(library_verify_root),library_verify_full,!library_verify_no_trash,verbose)); });
  auto* copy = library->add_subcommand("copy", "Create an independent asset with new instance IDs");
  copy->add_option("dir", copy_root)->required();
  copy->add_option("asset-id", copy_id)->required();
  presentation(copy);
  copy->callback([&] { render("library copy", app::copy_library(path(copy_root),copy_id,verbose)); });
  auto* asset = cli.add_subcommand("asset", "Create, inspect, check, and extract a standalone asset ZIP");
  asset->require_subcommand(1);
  std::vector<std::string> inputs;
  std::string output, title;
  auto* create = asset->add_subcommand("create", "Create a new asset ZIP without replacing an existing file");
  create->add_option("files", inputs, "Input files (directories are not supported)")->required()->expected(-1);
  create->add_option("-o,--output", output, "New output ZIP")->required();
  auto* title_option = create->add_option("--title", title, "Asset title");
  presentation(create);
  create->footer(
      "Interrupted create may leave a .am-create-<uuid> directory beside the output. Automatic cleanup of interrupted "
      "runs is not provided.");
  create->callback([&] {
    app::CreateAssetOptions o;
    for (const auto& f : inputs) o.files.push_back(path(f));
    o.output = path(output);
    if (title_option->count()) o.title = title;
    render("create", app::create_asset(o));
  });
  std::string inspect_path, validate_path, verify_path, extract_path, directory, level = "full";
  std::vector<std::string> verify_files, extract_files;
  bool manifest = false;
  auto* inspect = asset->add_subcommand("inspect", "Read the manifest summary (V1/V2, no payload reads)");
  inspect->add_option("zip", inspect_path)->required();
  presentation(inspect);
  inspect->callback([&] { render("inspect", app::inspect_asset(path(inspect_path))); });
  auto* validate = asset->add_subcommand("validate", "Check V1-V3 without reading payload streams");
  validate->add_option("zip", validate_path)->required();
  presentation(validate);
  validate->callback([&] { render("validate", app::validate_asset(path(validate_path))); });
  auto* verify = asset->add_subcommand("verify", "Check V1-V4 (full by default)");
  verify->add_option("zip", verify_path)->required();
  verify->add_option("--level", level, "quick, selective, or full")
      ->check(CLI::IsMember({"quick", "selective", "full"}));
  verify->add_option("--file", verify_files, "FileID to verify (repeatable, selective level)")
      ->expected(1)
      ->take_all()
      ->allow_extra_args(false);
  presentation(verify);
  verify->callback([&] {
    if (level == "selective" && verify_files.empty())
      throw CLI::ValidationError("--file", "Required with --level selective");
    app::VerifyAssetOptions o;
    o.file_ids = verify_files;
    o.level = level == "quick"       ? app::VerificationLevel::quick
              : level == "selective" ? app::VerificationLevel::selective
                                     : app::VerificationLevel::full;
    render("verify", app::verify_asset(path(verify_path), o));
  });
  std::string extract_names = "original";
  auto* extract = asset->add_subcommand("extract", "Extract current files into a new or empty directory");
  extract->add_option("zip", extract_path)->required();
  extract->add_option("-d,--directory", directory, "New or empty destination")->required();
  extract->add_option("--file", extract_files, "FileID to extract (repeatable)")
      ->expected(1)
      ->take_all()
      ->allow_extra_args(false);
  extract->add_option("--names", extract_names, "Output paths (default: original)")
      ->check(CLI::IsMember({"original", "stored"}));
  extract->add_flag("--manifest", manifest, "Also write the original manifest bytes");
  presentation(extract);
  extract->callback([&] {
    app::ExtractAssetOptions o;
    o.directory = path(directory);
    o.file_ids = extract_files;
    o.manifest = manifest;
    o.stored_names = extract_names == "stored";
    render("extract", app::extract_asset(path(extract_path), o));
  });
  auto dev = [&](const std::string& verb, const std::vector<std::string>& args) {
    auto r = app::development_command(verb, args);
    if (!r) {
      print_error(r.error(), true);
      code = 4;
    } else {
      std::cout << r->text;
      code = r->exit_code;
    }
  };
  cli.add_subcommand("version", "Print the build version")->group("Development")->callback([&] { dev("version", {}); });
  bool v4 = false;
  int count = 1;
  auto* uuid = cli.add_subcommand("uuid", "Generate UUIDv7 identifiers (UUIDv4 with --v4)")->group("Development");
  uuid->add_flag("--v4", v4);
  uuid->add_option("count", count)->check(CLI::NonNegativeNumber);
  uuid->callback([&] {
    dev("uuid",
        v4 ? std::vector<std::string>{"--v4", std::to_string(count)} : std::vector<std::string>{std::to_string(count)});
  });
  std::vector<std::string> probes;
  auto* probe = cli.add_subcommand("probe", "Probe content types and STL statistics")->group("Development");
  probe->add_option("files", probes)->required()->expected(-1);
  probe->callback([&] { dev("probe", probes); });
  std::string vol;
  auto* volumes = cli.add_subcommand("volumes", "List multi-volume candidates")->group("Development");
  volumes->add_option("dir", vol)->required();
  volumes->callback([&] { dev("volumes", {vol}); });
  std::string root, source;
  auto* zip_path = cli.add_subcommand("zip-path", "Map a container path")->group("Development");
  zip_path->add_option("root", root)->required();
  zip_path->add_option("source-path", source)->required();
  zip_path->callback([&] { dev("zip-path", {root, source}); });
  std::string bad_name;
  auto* fix = cli.add_subcommand("fix-name", "Repair CP437 mojibake")->group("Development");
  fix->add_option("text", bad_name)->required();
  fix->callback([&] { dev("fix-name", {bad_name}); });
  std::string excluded_path, excluded_file;
  auto* exclude = cli.add_subcommand("exclude", "Show an exclusion rule verdict")->group("Development");
  exclude->add_option("entry-path", excluded_path)->required();
  auto* excluded = exclude->add_option("file", excluded_file);
  exclude->callback([&] {
    dev("exclude", excluded->count() ? std::vector<std::string>{excluded_path, excluded_file}
                                     : std::vector<std::string>{excluded_path});
  });
  std::function<void(CLI::App*)> inherit_options=[&](CLI::App* app){for(auto* child:app->get_subcommands([](CLI::App*){return true;})){child->fallthrough();inherit_options(child);}};
  inherit_options(&cli);
  find->fallthrough(false);
  try {
    cli.parse(argc, argv);
    return finish();
  } catch (const CLI::ParseError& e) {
    code=cli.exit(e)==0?0:2;
    try {
      // CLI11 can report help or usage before assigning option variables.
      if (std::any_of(argv + 1, argv + argc, [](const char* arg) { return std::string_view(arg) == "--no-log"; }))
        no_log = true;
      if (export_command->count("--dry-run")) diagnostic_dry_run = true;
      const auto early_option = [&](const char* key, const char* env) {
        if (find->count(key)) return find->get_option(key)->as<std::string>();
        if (cli.count(key)) return cli.get_option(key)->as<std::string>();
        return CLI::detail::get_environment_value(env);
      };
      log_directory = early_option("--log-dir", "AM_LOG_DIR");
      log_level = early_option("--log-level", "AM_LOG_LEVEL");
      if (!code && cli.get_subcommands().empty()) selected_command = "help";
      initialize_logging();
      if (code) {
        auto error = am::Error::make(am::Errc::invalid_argument, "Invalid command arguments", e.what())
                         .id("am.diag.arguments_invalid");
        AM_LOG(error, "cli", "cli.error", "Invalid command arguments", {}, &error);
      }
    } catch (...) {}
    return finish();
  } catch (const std::exception& e) {
    auto error = am::Error::make(am::Errc::internal, "Command failed", e.what()).id("am.app.internal");
    if (json) std::cout << Json{{"command", selected_command}, {"error", error_value(error)}}.dump() << '\n';
    print_error(error, verbose);
    code = 4;
    return finish();
  } catch (...) {
    std::cerr << app::message_text("am.app.internal") << '\n';
    code = 4;
    return finish();
  }
}
