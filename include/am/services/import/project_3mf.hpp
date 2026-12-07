#pragma once
// 3MF project recognition by OPC (T-054 item 2, TZ 6.4.5). One rule for the
// folder scan, ZIP inputs and archives nested in ZIP/RAR/7z: a 3MF is a ZIP whose
// _rels/.rels names the 3D model part, with part names compared without ASCII
// case. The earlier exact-name rule (3D/3dmodel.model) remains a fallback.

#include <array>
#include <cstdint>
#include <functional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "am/foundation/result.hpp"
#include "am/storage/asset_zip/reader.hpp"

namespace am::import {
enum class Project3mfBasis { none, opc, name };
struct Project3mf {
  Project3mfBasis basis = Project3mfBasis::none;
  // Why OPC recognition did not apply: no_rels, rels_too_large, rels_invalid,
  // no_model_relationship, model_missing. Empty when recognized by OPC.
  std::string reason;
  bool project() const noexcept { return basis != Project3mfBasis::none; }
};
struct Project3mfEntry {
  std::string name;  // raw ZIP record name
  std::uint64_t size = 0;
  bool regular = true;
};
// Reads one record, refusing more than `limit` actual bytes.
using Project3mfReader = std::function<Result<std::string>(std::size_t index, std::uint64_t limit)>;
// Hypothesis, not a product norm: a package relationship part above this size is not a 3MF.
inline constexpr std::uint64_t project_3mf_rels_limit = 64 * 1024;
inline constexpr std::string_view project_3mf_model_type = "http://schemas.microsoft.com/3dmanufacturing/2013/01/3dmodel";

// Cancellation and budget errors from the reader propagate; other read or
// parse failures fall back to the name rule.
Result<Project3mf> detect_project_3mf(std::span<const Project3mfEntry>, const Project3mfReader&);

// Shared decision for the scan sites: rethrows cancellation, logs the
// informational name fallback (project_3mf_by_name) and returns project().
bool project_3mf(const Result<Project3mf>&);

// Adapter for ZipInput and InputArchive (ordinary ZIP records only).
template <class Archive>
Result<Project3mf> detect_project_3mf(const Archive& zip) {
  std::vector<Project3mfEntry> entries;
  for (const auto& entry : zip.entries())
    entries.push_back({entry.info.raw_name, entry.info.uncompressed_size, entry.info.kind == asset_zip::EntryKind::regular});
  return detect_project_3mf(entries, [&](std::size_t index, std::uint64_t limit) -> Result<std::string> {
    auto stream = zip.open_entry(zip.entries()[index].info.index);
    if (!stream) return stream.error();
    std::string out;
    std::array<std::byte, 8192> block{};
    for (;;) {
      auto n = stream->read(block);
      if (!n) return n.error();
      if (!*n) break;
      if (out.size() + *n > limit)
        return Error::make(Errc::resource_exhausted, "3MF relationship part exceeds its limit").id("am.import.project_3mf_rels_too_large");
      out.append(reinterpret_cast<const char*>(block.data()), *n);
    }
    return out;
  });
}
}  // namespace am::import
