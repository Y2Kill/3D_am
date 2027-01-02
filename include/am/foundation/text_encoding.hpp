#pragma once
// Decoding of archive entry names (ADR-0012).
//
// Some archivers store UTF-8 names WITHOUT the UTF-8 flag (bit 11); tools that fall back to
// CP437 show "ΓÇô" instead of "–". Order of detection used by the importer:
//   1. general-purpose flag bit 11 set          -> UTF-8
//   2. Info-ZIP Unicode Path extra field 0x7075 -> UTF-8 from extra field
//   3. all legacy names are strictly valid UTF-8 -> UTF-8 (ADR-0041)
//   4. one archive-wide statistical guess among seven Microsoft codepages
//   5. user override per archive
// The raw bytes are always kept in the manifest when (3) fails.

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <optional>
#include <vector>

namespace am::text {

enum class Codepage { utf8, cp437, cp866, cp1251, cp850, gbk, cp932, cp949 };

std::optional<Codepage> codepage_from_name(std::string_view);
// Strict decoding rejects undefined codes and truncated multibyte sequences.
bool decode_strict(std::span<const std::uint8_t>, Codepage, std::string&);
// A preview may end inside the last code point. A complete file may not.
// Accept UTF-8, BOM-marked UTF-16 and recognizable Windows-1251 text.
std::optional<std::string> decode_preview(std::span<const std::uint8_t> bytes, bool partial);

struct EncodingAlternative {
  Codepage codepage;
  std::vector<std::string> sample;
};
struct ArchiveEncodingGuess {
  std::optional<Codepage> chosen;
  bool exact=false, ask=false;
  double margin=0;
  std::size_t legacy_count=0;
  std::vector<EncodingAlternative> alternatives;
};
// Pass only names without bit 11 / valid 0x7075. ASCII does not vote.
ArchiveEncodingGuess guess_archive_encoding(std::span<const std::span<const std::uint8_t>>);

std::string_view codepage_name(Codepage cp);

// Strict UTF-8 validation (rejects overlongs, surrogates, > U+10FFFF).
bool is_valid_utf8(std::span<const std::uint8_t> bytes);
inline bool is_valid_utf8(std::string_view s) {
  return is_valid_utf8({reinterpret_cast<const std::uint8_t*>(s.data()), s.size()});
}
bool is_ascii(std::span<const std::uint8_t> bytes);

// Compatibility decoder: the original single-byte pages retain replacement
// behavior. For strict validation and all new pages use decode_strict.
std::string decode(std::span<const std::uint8_t> bytes, Codepage cp);

struct NameGuess {
  Codepage codepage = Codepage::utf8;
  std::string utf8;          // decoded name
  bool exact = false;        // true for ASCII / valid UTF-8; false for statistical guesses
  double confidence = 1.0;   // 0..1, only meaningful when !exact
};

// Historical per-name steps 3–4, retained for non-archive uses and plans v1–v4.
NameGuess guess_name_encoding(std::span<const std::uint8_t> raw);

// Repairs a string that was produced by decoding UTF-8 bytes as CP437
// ("ΓÇô" -> "–"). Returns the input unchanged when it is not such mojibake.
// Useful to post-process inventories made by tools like Python's zipfile.
std::string repair_cp437_mojibake(std::string_view utf8);

// Encode UTF-8 text back to a single-byte codepage; returns false if some
// character is not representable.
bool encode(std::string_view utf8, Codepage cp, std::string& out_bytes);

std::string to_base64(std::span<const std::uint8_t> bytes);

}  // namespace am::text
