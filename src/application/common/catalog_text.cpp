#include "am/application/catalog_session.hpp"

#include <algorithm>
#include "am/foundation/text_encoding.hpp"
#include "preview_digest.hpp"

namespace am::application {
Result<TextPreview> CatalogSession::text_file(const repository::AssetRef& ref, std::string_view file,
                                              std::string_view manifest, std::stop_token stop) {
  try {
    constexpr std::uint64_t limit = 1024 * 1024;  // Hypothesis: text preview byte limit.
    auto cancelled = [] { return Error::make(Errc::cancelled, "Text load cancelled").id("am.cancelled"); };
    auto damaged = [] { return Error::make(Errc::corrupt_data, "Invalid text source").id("am.manifest.stream_mismatch"); };
    if (stop.stop_requested()) return cancelled();
    if (ref.library_id != library_id()) return Error::make(Errc::conflict, "Library changed").id("am.conflict");
    auto snap = library_.assets().snapshot(ref, true);
    if (!snap) return snap.error();
    if (snap->base().manifest_sha256 != manifest)
      return Error::make(Errc::conflict, "Asset changed").id("am.conflict");
    const auto& files = snap->manifest().known().at("files");
    const auto item = std::find_if(files.begin(), files.end(), [&](const auto& f) {
      return f.at("id").template get_ref<const std::string&>() == file;
    });
    if (item == files.end()) return Error::make(Errc::not_found, "Text file missing").id("am.not_found");
    const auto& path = item->at("storage_path").get_ref<const std::string&>();
    const auto entries = snap->archive().entries();
    const auto entry = std::find_if(entries.begin(), entries.end(), [&](const auto& e) { return e.raw_name == path; });
    if (entry == entries.end()) return damaged();
    const bool partial = entry->uncompressed_size > limit;
    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(std::min(limit, entry->uncompressed_size)));
    asset_zip::ReadBudget budget{limit};
    auto stream = snap->archive().open_entry(entry->index, budget, !partial);
    if (!stream) return stream.error();
    auto remaining = std::as_writable_bytes(std::span(bytes));
    while (!remaining.empty()) {
      if (stop.stop_requested()) return cancelled();
      auto n = stream->read(remaining.first(std::min<std::size_t>(remaining.size(), 65536)));
      if (!n) return n.error();
      if (!*n) return damaged();
      remaining = remaining.subspan(*n);
    }
    // Validated EOF (including CRC) and digest are only possible for a complete read.
    if (!partial) {
      std::byte tail{};
      auto n = stream->read({&tail, 1});
      if (!n) return n.error();
      const auto verified = stream->verification();
      if (*n || !verified || !verified->sha256 || detail::hex(*verified->sha256) != item->at("sha256").get_ref<const std::string&>())
        return damaged();
    }
    if (stop.stop_requested()) return cancelled();
    return TextPreview{text::decode_preview(bytes, partial), partial};
  } catch (const std::bad_alloc&) {
    return Error::make(Errc::resource_exhausted, "Text allocation failed").id("am.catalog.out_of_memory");
  } catch (...) {
    return Error::make(Errc::internal, "Text read failed").id("am.catalog.error");
  }
}
}  // namespace am::application
