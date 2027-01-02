#pragma once
#include "am/application/catalog_session.hpp"

#include <algorithm>
#include <map>

#include "am/processing/geometry/three_mf.hpp"

#include "am/services/model_axis.hpp"
#include "preview_digest.hpp"

namespace am::application::detail {
using namespace asset_zip;

inline Error package_limit() {
  return Error::make(Errc::resource_exhausted,"3MF exceeds budget").op("model.limit").id("am.model.too_large");
}
inline Error invalid_package() {
  return Error::make(Errc::corrupt_data,"Invalid 3MF package").id("am.model.invalid_3mf");
}
inline Error package_error(const Error& error) {
  if (error.message_id == "am.zip.out_of_memory")
    return Error::make(Errc::resource_exhausted,"ZIP allocation failed").id("am.model.too_large");
  if (error.code == Errc::resource_exhausted) return package_limit();
  return invalid_package();
}

struct PartOrder {
  bool operator()(std::string_view a, std::string_view b) const {
    auto fold = [](unsigned char x) { return x >= 'A' && x <= 'Z' ? x + ('a'-'A') : int(x); };
    return std::lexicographical_compare(a.begin(),a.end(),b.begin(),b.end(),
        [&](auto x,auto y) { return fold(x) < fold(y); });
  }
};

template<class T>
Result<T> read_package(EntryStream& stream, std::uint64_t size, std::string_view sha,
                                    geometry::ModelLimits limits, std::stop_token stop,
                                    const CatalogSession::ModelProgress& progress, auto consume) {
  // Hypotheses: compressed package in memory and cumulative inflated parts.
  constexpr std::uint64_t package_bytes = image::PictureLimits::package, part_bytes = 2ULL << 30;
  if (size > package_bytes || size > limits.working_bytes) return package_limit();
  limits.working_bytes -= size;
  std::vector<std::byte> data(static_cast<std::size_t>(size));
  std::size_t offset = 0;
  std::byte eof{};
  auto cancelled = [] { return Error::make(Errc::cancelled,"3MF cancelled").id("am.cancelled"); };
  auto changed = [] { return Error::make(Errc::corrupt_data,"3MF digest mismatch").id("am.model.source_changed"); };
  for (;;) {
    if (stop.stop_requested()) return cancelled();
    auto n = stream.read(offset == size ? std::span(&eof,1) :
        std::span(data).subspan(offset,std::min<std::size_t>(size-offset,64*1024)));
    if (!n) return n.error();
    if (!*n) break;
    offset += *n;
    if (offset > size) return changed();
    if (progress) progress(offset,size);
  }
  const auto verified = stream.verification();
  if (offset != size || !verified || !verified->sha256 || am::application::detail::hex(*verified->sha256) != sha) return changed();
  auto source = memory_source(std::move(data));
  if (!source) return package_error(source.error());

  // Bound central directory copies, local extras and per-entry bookkeeping
  // before opening, then charge the retained metadata and lookup table.
  ZipLimits zip_limits;
  constexpr std::uint64_t record = sizeof(EntryInfo) + 128;
  zip_limits.max_entries = std::min(zip_limits.max_entries,limits.working_bytes/4/record);
  zip_limits.max_directory_bytes = std::min(zip_limits.max_directory_bytes,limits.working_bytes/8);
  auto zip = ZipArchive::open(*source,zip_limits,ZipReadProfile::input);
  if (!zip) return package_error(zip.error());
  std::map<std::string_view,std::size_t,PartOrder> index;
  for (const auto& e : zip->entries()) {
    if (stop.stop_requested()) return cancelled();
    const auto charge = record + e.raw_name.capacity() + e.utf8_name.capacity() +
        e.central_extra.capacity() + e.local_extra.capacity() + e.comment.capacity();
    if (charge > limits.working_bytes) return package_limit();
    limits.working_bytes -= charge;
    if (!index.emplace(e.raw_name,e.index).second) return invalid_package();
  }
  ReadBudget budget(part_bytes);
  geometry::OpenPart open = [&](std::string_view name) -> Result<geometry::PartStream> {
    const auto at = index.find(name);
    if (at == index.end()) return Error::make(Errc::not_found,"No such 3MF part");
    if (zip->entries()[at->second].kind != EntryKind::regular) return invalid_package();
    auto part = zip->open_entry(at->second,budget);
    if (!part) return package_error(part.error());
    return geometry::PartStream([in = std::make_shared<EntryStream>(std::move(*part))]
        (std::span<std::uint8_t> block) -> Result<std::size_t> {
      auto n = in->read(std::as_writable_bytes(block));
      if (!n) return package_error(n.error());
      return *n;
    });
  };
  return consume(open,index,limits,stop);
}
}  // namespace am::application::detail
