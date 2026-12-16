#include "warning_key.hpp"

#include <algorithm>
#include <iterator>

#include "am/foundation/unicode.hpp"

namespace am::metadata {
namespace {
struct Mapping {
  char32_t code;
  unsigned offset, size;
};
#include "warning_tables.inc"

// Input has already passed UTF-8 validation. Keep the original slice for unmapped scalars.
char32_t next(std::string_view input, std::size_t& pos) {
  const auto lead = static_cast<unsigned char>(input[pos++]);
  if (lead < 0x80) return lead;
  const unsigned length = lead < 0xe0 ? 2u : lead < 0xf0 ? 3u : 4u;
  char32_t cp = lead & (0x7fu >> length);
  for (unsigned n = 1; n < length; ++n) cp = (cp << 6) | (static_cast<unsigned char>(input[pos++]) & 0x3fu);
  return cp;
}

template <std::size_t N>
std::string mapped(std::string_view input, const Mapping (&table)[N], const unsigned char* data) {
  std::string out;
  for (std::size_t pos = 0; pos < input.size();) {
    const auto start = pos;
    const auto cp = next(input, pos);
    const auto it = std::lower_bound(std::begin(table), std::end(table), cp,
                                     [](const Mapping& m, char32_t key) { return m.code < key; });
    if (it != std::end(table) && it->code == cp)
      out.append(reinterpret_cast<const char*>(data + it->offset), it->size);
    else
      out.append(input.substr(start, pos - start));
  }
  return out;
}

bool white_space(char32_t cp) {
  return (cp >= 9 && cp <= 13) || cp == 0x20 || cp == 0x85 || cp == 0xa0 || cp == 0x1680 ||
         (cp >= 0x2000 && cp <= 0x200a) || cp == 0x2028 || cp == 0x2029 || cp == 0x202f || cp == 0x205f || cp == 0x3000;
}
}  // namespace

Result<std::string> tag_warning_key(std::string_view tag) {
  try {
    if (!unicode::is_valid_utf8(tag))
      return Error::make(Errc::invalid_argument, "Invalid tag encoding").id("am.metadata.invalid_argument");
    auto nfkc = unicode::nfc(mapped(tag, compatibility_map, compatibility_map_data));
    if (!nfkc) return nfkc.error();
    auto folded = mapped(*nfkc, fold_map, fold_map_data);
    std::string key;
    bool space = false;
    for (std::size_t pos = 0; pos < folded.size();) {
      const auto start = pos;
      if (white_space(next(folded, pos))) {
        space = !key.empty();
      } else {
        if (space) key += ' ';
        key.append(folded, start, pos - start);
        space = false;
      }
    }
    return key;
  } catch (const std::bad_alloc&) {
    return Error::make(Errc::resource_exhausted, "Tag comparison allocation failed").id("am.db.out_of_memory");
  }
}
}  // namespace am::metadata
