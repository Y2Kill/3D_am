#include "am/storage/archive/host_client.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <fstream>
#include <limits>
#include <set>

#include "am/foundation/log.hpp"
#include "am/foundation/paths.hpp"
#include "am/foundation/signature.hpp"
#include "am/foundation/unicode.hpp"
#include "host_process.hpp"

namespace am::archive {
namespace {
using namespace wire;
std::string text(const Frame& f) { return {reinterpret_cast<const char*>(f.body.data()), f.body.size()}; }
Error remote(const Json& j) {
  const auto id = j.str("message_id");
  const std::set<std::string> allowed{
      "am.archive.not_archive",      "am.archive.encrypted",     "am.archive.volume_missing",
      "am.archive.volume_order",     "am.archive.corrupt",       "am.archive.host_failed",
      "am.archive.host_unavailable", "am.import.limit_exceeded", "am.archive.unsupported_split"};
  if (!allowed.contains(id)) throw std::runtime_error("unknown host error");
  std::string limit;
  if(const auto* name=j.find(0,"limit")) {
    limit=j.string(*name);
    if(id!="am.import.limit_exceeded" || (limit!="max_entries" && limit!="max_name_bytes"))
      throw std::runtime_error("invalid host limit");
  }
  const auto code = id == "am.archive.encrypted" || id == "am.import.limit_exceeded" ||
                            id == "am.archive.host_unavailable" || id == "am.archive.unsupported_split"
                        ? Errc::unsupported
                    : id == "am.archive.host_failed" ? Errc::io_error
                                                     : Errc::corrupt_data;
  return failure(code, id, std::move(limit));
}
std::string utf8(const std::filesystem::path& path) {
  auto p = path.u8string();
  return {p.begin(), p.end()};
}
std::uint32_t index(const Json& j, const json::Node& n) {
  auto v = j.number(n);
  if (v > std::numeric_limits<std::uint32_t>::max()) throw std::runtime_error("invalid index");
  return static_cast<std::uint32_t>(v);
}
}  // namespace
struct ArchiveHostClient::Impl {
  HostOptions options;
  std::unique_ptr<wire::Process> process;
  ArchiveEngine engine;
  HostArchive archive;
  std::vector<std::pair<std::filesystem::path,paths::FileIdentity>> identities;
  Result<void> unchanged(std::stop_token stop) {
    for (const auto& [name,expected]:identities) {
      if (stop.stop_requested()) return wire::failure(Errc::cancelled,"am.archive.cancelled");
      auto file=paths::open_source(name);
      if (!file || (*file)->identity()!=expected) {
        process->terminate();
        return wire::failure(Errc::conflict,"am.import.source_changed");
      }
    }
    return {};
  }
  bool opened = false;
  std::uint64_t received = 0, packed = 0;
  Result<void> limit(std::string name) {
    process->terminate();
    return wire::failure(Errc::unsupported, "am.import.limit_exceeded", std::move(name));
  }
};
ArchiveHostClient::ArchiveHostClient(std::unique_ptr<Impl> p) : impl_(std::move(p)) {}
ArchiveHostClient::ArchiveHostClient(ArchiveHostClient&&) noexcept = default;
ArchiveHostClient& ArchiveHostClient::operator=(ArchiveHostClient&&) noexcept = default;
ArchiveHostClient::~ArchiveHostClient() = default;
bool HostExtractReport::success() const noexcept {
  return std::all_of(entries.begin(), entries.end(), [](const auto& e) { return !e.problem; });
}
const ArchiveEngine& ArchiveHostClient::engine_info() const noexcept { return impl_->engine; }
const HostLimits& ArchiveHostClient::limits() const noexcept { return impl_->options.limits; }
const HostArchive& ArchiveHostClient::archive() const noexcept { return impl_->archive; }
Result<ArchiveHostClient> ArchiveHostClient::start(HostOptions options, std::stop_token stop) {
  try {
    if (stop.stop_requested()) return wire::failure(Errc::cancelled, "am.archive.cancelled");
    if (!options.limits.max_entries || !options.limits.max_name_bytes || !options.limits.max_directory_bytes ||
        !options.limits.max_unpacked_bytes || !options.limits.max_entry_bytes ||
        !std::isfinite(options.limits.max_ratio) || options.limits.max_ratio <= 0 ||
        options.limits.max_seconds_per_container.count() <= 0 || !options.limits.memory_bytes)
      return wire::failure(Errc::invalid_argument, "am.archive.invalid_request");
#if !AM_ARCHIVE_HOST_ENABLED
    if (options.executable.empty()) return wire::failure(Errc::not_found, "am.archive.host_unavailable");
#endif
    const HostLimits ceiling;
    options.limits.max_entries = std::min(options.limits.max_entries, ceiling.max_entries);
    options.limits.max_name_bytes = std::min(options.limits.max_name_bytes, ceiling.max_name_bytes);
    options.limits.max_directory_bytes = std::min(options.limits.max_directory_bytes, ceiling.max_directory_bytes);
    options.limits.max_entry_bytes = std::min(options.limits.max_entry_bytes, ceiling.max_entry_bytes);
    options.limits.max_unpacked_bytes = std::min(options.limits.max_unpacked_bytes, ceiling.max_unpacked_bytes);
    if (!options.debug_log)
      options.debug_log = [](std::string_view s) {
        AM_LOG(debug, "storage.archive", "archive.host.stderr", "Archive host diagnostic",
               {{"stderr", std::string(s), log::FieldKind::path}});
      };
    auto p = std::make_unique<Impl>();
    p->options = std::move(options);
    auto child = wire::Process::start(p->options);
    if (!child) return child.error();
    p->process = std::move(*child);
    auto frame = p->process->receive(stop);
    if (!frame) return frame.error();
    if (frame->type == wire::error) return remote(Json(text(*frame)));
    if (frame->type != wire::hello) return wire::failure(Errc::corrupt_data, "am.archive.host_failed");
    Json j(text(*frame));
    if (j.num("protocol") != 1) return wire::failure(Errc::unsupported, "am.archive.host_incompatible");
    p->engine = {1, j.str("engine"), j.str("engine_version"), j.str("engine_sha256")};
    if (p->engine.engine != "7-zip" || p->engine.version.empty() || p->engine.sha256.size() != 64 ||
        p->engine.sha256.find_first_not_of("0123456789abcdef") != std::string::npos)
      return wire::failure(Errc::corrupt_data, "am.archive.host_failed");
    return ArchiveHostClient(std::move(p));
  } catch (const std::bad_alloc&) {
    return wire::failure(Errc::resource_exhausted, "am.archive.host_failed");
  } catch (...) {
    return wire::failure(Errc::corrupt_data, "am.archive.host_failed");
  }
}
Result<ArchiveEngine> ArchiveHostClient::engine(HostOptions options, std::stop_token stop) {
  try {
    auto client = start(std::move(options), stop);
    if (!client) return client.error();
    return client->engine_info();
  } catch (const std::bad_alloc&) {
    return wire::failure(Errc::resource_exhausted, "am.archive.host_failed");
  } catch (...) {
    return wire::failure(Errc::internal, "am.archive.host_failed");
  }
}
void ArchiveHostClient::close() noexcept {
  if (impl_ && impl_->process) impl_->process->terminate();
}
Result<HostArchive> ArchiveHostClient::open(const std::vector<std::filesystem::path>& volumes, std::stop_token stop) {
  try {
    if (impl_->opened || volumes.empty()) return wire::failure(Errc::invalid_argument, "am.archive.invalid_request");
    if (stop.stop_requested()) return wire::failure(Errc::cancelled,"am.archive.cancelled");
    std::vector<std::filesystem::path> names;
    for (const auto& volume:volumes) {
      auto name=std::filesystem::absolute(volume);
      if (!unicode::is_valid_utf8(utf8(name)))
        return wire::failure(Errc::invalid_argument,"am.archive.volume_name_invalid_utf8");
      names.push_back(std::move(name));
    }
    impl_->identities.clear();
    std::array<std::uint8_t, kSignatureProbeBytes> bytes{};
    std::size_t count=0;
    for (const auto& name:names) {
      if (stop.stop_requested()) return wire::failure(Errc::cancelled,"am.archive.cancelled");
      auto file=paths::open_source(name);
      if (!file) return wire::failure(Errc::io_error,"am.archive.source_unavailable");
      if (impl_->identities.empty()) {
        auto n=(*file)->read_at(0,std::as_writable_bytes(std::span(bytes)));
        if (!n) return wire::failure(Errc::io_error,"am.archive.source_unavailable");
        count=*n;
      }
      impl_->identities.emplace_back(name,(*file)->identity());
    }
    const auto kind = detect_kind(std::span(bytes.data(),count));
    const std::string format = kind == FileKind::rar4       ? "rar4"
                               : kind == FileKind::rar5     ? "rar5"
                               : kind == FileKind::sevenzip ? "7z"
                                                            : "";
    if (format.empty()) return wire::failure(Errc::unsupported, "am.archive.not_archive");
    std::string request = "{\"format\":" + wire::quote(format) + ",\"volumes\":[";
    for (std::size_t i = 0; i < volumes.size(); ++i) {
      if (i) request += ',';
      request += wire::quote(utf8(names[i]));
    }
    const auto& limits = impl_->options.limits;
    request += "],\"max_entries\":" + std::to_string(limits.max_entries) +
               ",\"max_name_bytes\":" + std::to_string(limits.max_name_bytes) + "}";
    auto sent = impl_->process->send(wire::open, request, stop);
    if (!sent) {
      close();
      return sent.error();
    }
    auto f = impl_->process->receive(stop);
    if (!f) {
      close();
      return f.error();
    }
    if (auto checked=impl_->unchanged(stop); !checked) return checked.error();
    Json j(text(*f));
    if (f->type == wire::error) {
      auto e = remote(j);
      close();
      return e;
    }
    if (f->type != wire::opened) throw std::runtime_error("expected opened");
    HostArchive a;
    a.format = j.str("format");
    a.solid = j.boolean(j.at(0, "solid"));
    if (a.format != format) throw std::runtime_error("format mismatch");
    const auto& entries = j.at(0, "entries");
    if (entries.kind != json::Kind::array) throw std::runtime_error("expected array");
    if (entries.children.size() > limits.max_entries) return impl_->limit("max_entries").error();
    for (auto n : entries.children) {
      HostEntry e;
      e.index = index(j, j.at(n, "index"));
      if (e.index != a.entries.size()) throw std::runtime_error("non-sequential index");
      e.path = j.string(j.at(n, "path"));
      if (const auto* value = j.find(n, "method_name")) e.method_name = j.string(*value);
      if (const auto* value = j.find(n, "path_invalid")) e.path_invalid = j.boolean(*value);
      if (const auto* value = j.find(n, "is_link")) e.is_link = j.boolean(*value);
      if (const auto* value = j.find(n, "is_special")) e.is_special = j.boolean(*value);
      if (e.path.size() > limits.max_name_bytes) return impl_->limit("max_name_bytes").error();
      const auto optional = [&](std::string_view key) -> std::optional<std::uint64_t> {
        const auto& value = j.at(n, key);
        return j.null(value) ? std::nullopt : std::optional(j.number(value));
      };
      e.size = optional("size");
      e.packed = optional("packed");
      e.mtime = optional("mtime");
      if (auto crc = optional("crc32")) {
        if (*crc > UINT32_MAX) throw std::runtime_error("invalid CRC");
        e.crc32 = static_cast<std::uint32_t>(*crc);
      }
      e.is_dir = j.boolean(j.at(n, "is_dir"));
      e.encrypted = j.boolean(j.at(n, "encrypted"));
      if(e.is_special && (e.is_link || e.is_dir))throw std::runtime_error("conflicting entry kinds");
      auto path = e.path;
      if (e.is_dir && !path.empty() && (path.back() == '/' || path.back() == '\\')) path.pop_back();
      auto checked = paths::check_container_path(path, paths::ContainerPathProfile::plain);
      e.unsafe_path = !checked || e.path_invalid;
      if (e.path_invalid) e.path_problem = "name_invalid_unicode";
      else if (!checked) e.path_problem = checked.error().ctx.detail;
      a.entries.push_back(std::move(e));
    }
    const auto& volume_nodes = j.at(0, "volumes");
    if (volume_nodes.kind != json::Kind::array || volume_nodes.children.size() != volumes.size())
      throw std::runtime_error("invalid volume list");
    const auto used_count = j.num("used_volumes");
    if (!used_count || used_count > volumes.size()) throw std::runtime_error("invalid used volume count");
    bool unused_seen = false;
    for (auto n : volume_nodes.children) {
      HostVolume v;
      const auto i = j.number(j.at(n, "index"));
      if (i != a.volumes.size()) throw std::runtime_error("invalid volume index");
      v.index = static_cast<std::size_t>(i);
      v.used = j.boolean(j.at(n, "used"));
      const auto& size = j.at(n, "size");
      if (!j.null(size)) v.size = j.number(size);
      if (a.format == "7z" && (j.find(n, "first") || j.find(n, "last")))
        throw std::runtime_error("invented 7z volume flags");
      for (auto [key, dst] : {std::pair{"first", &v.first}, std::pair{"last", &v.last}})
        if (const auto* flag = j.find(n, key); flag && !j.null(*flag)) *dst = j.boolean(*flag);
      if (v.used) {
        if (unused_seen || !v.size) throw std::runtime_error("invalid used volume");
        if (v.first && *v.first != (v.index == 0)) {
          close();
          return wire::failure(Errc::corrupt_data, "am.archive.volume_order");
        }
        if (v.last && *v.last != (v.index + 1 == used_count)) {
          close();
          return wire::failure(Errc::corrupt_data, *v.last ? "am.archive.volume_order" : "am.archive.volume_missing");
        }
        if (*v.size > UINT64_MAX - impl_->packed) throw std::runtime_error("volume size overflow");
        impl_->packed += *v.size;
        ++a.used_volumes;
      } else
        unused_seen = true;
      a.volumes.push_back(v);
    }
    if (a.used_volumes != used_count) throw std::runtime_error("volume count mismatch");
    a.unused_volumes = volumes.size() - a.used_volumes;
    a.tail_bytes = j.num("tail_bytes");
    if (a.tail_bytes > impl_->packed) throw std::runtime_error("invalid archive tail");
    impl_->packed -= a.tail_bytes;
    impl_->archive = a;
    impl_->opened = true;
    return a;
  } catch (const std::bad_alloc&) {
    close();
    return wire::failure(Errc::resource_exhausted, "am.archive.host_failed");
  } catch (...) {
    close();
    return wire::failure(Errc::corrupt_data, "am.archive.host_failed");
  }
}
Result<HostExtractReport> ArchiveHostClient::extract(std::vector<std::uint32_t> indices, Sink sink,
                                                     std::stop_token stop) {
  try {
#ifdef AM_T090
    t090::Scope timer(t090::host);
#endif
    if (!impl_->opened || !sink) return wire::failure(Errc::invalid_argument, "am.archive.invalid_request");
    if (auto checked=impl_->unchanged(stop); !checked) return checked.error();
    std::sort(indices.begin(), indices.end());
    if (std::adjacent_find(indices.begin(), indices.end()) != indices.end())
      return wire::failure(Errc::invalid_argument, "am.archive.invalid_request");
    std::string request = "{\"indices\":[";
    for (std::size_t i = 0; i < indices.size(); ++i) {
      if (indices[i] >= impl_->archive.entries.size())
        return wire::failure(Errc::invalid_argument, "am.archive.invalid_request");
      if (i) request += ',';
      request += std::to_string(indices[i]);
    }
    request += "]}";
    auto sent = impl_->process->send(wire::extract, request, stop);
    if (!sent) {
      close();
      return sent.error();
    }
    HostExtractReport report;
    std::optional<std::uint32_t> active;
    std::uint64_t received = 0, pass_received = 0;
    for (;;) {
      auto frame = impl_->process->receive(stop);
      if (!frame) {
        close();
        return frame.error();
      }
      if (frame->type == wire::data) {
        if (!active) throw std::runtime_error("data outside entry");
        const auto n = frame->body.size();
        const auto& limits = impl_->options.limits;
        if (n > limits.max_unpacked_bytes - impl_->received) return impl_->limit("max_unpacked_bytes").error();
        if (n > limits.max_entry_bytes - received) return impl_->limit("max_entry_bytes").error();
        impl_->received += n;
        received += n;
        pass_received += n;
        const auto packed = impl_->archive.entries[*active].packed;
        if (packed && *packed &&
            static_cast<long double>(received) > static_cast<long double>(*packed) * limits.max_ratio)
          return impl_->limit("max_ratio").error();
        if (static_cast<long double>(pass_received) >
            static_cast<long double>(std::max<std::uint64_t>(1, impl_->packed)) * limits.max_ratio)
          return impl_->limit("max_ratio").error();
        auto written = sink(*active, frame->body);
        if (!written) {
          close();
          return written.error();
        }
        continue;
      }
      Json j(text(*frame));
      if (frame->type == wire::error) {
        if (auto checked=impl_->unchanged(stop); !checked) return checked.error();
        auto e = remote(j);
        close();
        return e;
      }
      if (frame->type == wire::begin) {
        auto i = index(j, j.at(0, "index"));
        if (active || report.entries.size() >= indices.size() || indices[report.entries.size()] != i)
          throw std::runtime_error("unexpected entry begin");
        active = i;
        received = 0;
      } else if (frame->type == wire::end) {
        auto i = index(j, j.at(0, "index"));
        if (!active || i != *active) throw std::runtime_error("unexpected entry end");
        HostEntryResult e{i, received, j.str("result"), {}};
        const std::set<std::string> results{"ok",          "data_error",  "crc_error", "unexpected_end",
                                            "unavailable", "unsupported", "encrypted", "other"};
        if (!results.contains(e.result)) throw std::runtime_error("unknown entry result");
        const auto& entry = impl_->archive.entries[i];
        if (e.result != "ok" || entry.encrypted || (entry.size && *entry.size != received)) {
          const bool unsupported = entry.encrypted || e.result == "encrypted" || e.result == "unsupported";
          const auto id = entry.encrypted || e.result == "encrypted" ? "am.archive.encrypted"
                          : e.result == "unsupported"                ? "am.archive.entry_unsupported"
                          : e.result == "unexpected_end" || (entry.size && received < *entry.size)
                              ? "am.archive.entry_truncated"
                              : "am.archive.entry_corrupt";
          e.problem = wire::failure(unsupported ? Errc::unsupported : Errc::corrupt_data, id, std::to_string(i));
        }
        report.entries.push_back(std::move(e));
        active.reset();
      } else if (frame->type == wire::done) {
        if (auto checked=impl_->unchanged(stop); !checked) return checked.error();
        if (active || report.entries.size() != indices.size()) throw std::runtime_error("incomplete extract response");
        if (!j.boolean(j.at(0, "ok")) && report.success())
          return wire::failure(Errc::corrupt_data, "am.archive.corrupt");
        return report;
      } else
        throw std::runtime_error("unexpected frame");
    }
  } catch (const std::bad_alloc&) {
    close();
    return wire::failure(Errc::resource_exhausted, "am.archive.host_failed");
  } catch (...) {
    close();
    return wire::failure(Errc::corrupt_data, "am.archive.host_failed");
  }
}
}  // namespace am::archive
