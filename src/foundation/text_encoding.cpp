#include "am/foundation/text_encoding.hpp"

#include <array>
#include <algorithm>
#include <cmath>

namespace am::text {
namespace {

#include "codepage_tables.inc"

std::span<const char16_t> multibyte_table(Codepage cp) {
  switch(cp) {
    case Codepage::gbk: return kCp936;
    case Codepage::cp932: return kCp932;
    case Codepage::cp949: return kCp949;
    default: return {};
  }
}

// Upper halves (0x80..0xFF) of the supported single-byte code pages.
constexpr std::array<char16_t, 128> kCp437 = {
    u'Ç', u'ü', u'é', u'â', u'ä', u'à', u'å', u'ç', u'ê', u'ë', u'è', u'ï', u'î', u'ì', u'Ä', u'Å',
    u'É', u'æ', u'Æ', u'ô', u'ö', u'ò', u'û', u'ù', u'ÿ', u'Ö', u'Ü', u'¢', u'£', u'¥', u'₧', u'ƒ',
    u'á', u'í', u'ó', u'ú', u'ñ', u'Ñ', u'ª', u'º', u'¿', u'⌐', u'¬', u'½', u'¼', u'¡', u'«', u'»',
    u'░', u'▒', u'▓', u'│', u'┤', u'╡', u'╢', u'╖', u'╕', u'╣', u'║', u'╗', u'╝', u'╜', u'╛', u'┐',
    u'└', u'┴', u'┬', u'├', u'─', u'┼', u'╞', u'╟', u'╚', u'╔', u'╩', u'╦', u'╠', u'═', u'╬', u'╧',
    u'╨', u'╤', u'╥', u'╙', u'╘', u'╒', u'╓', u'╫', u'╪', u'┘', u'┌', u'█', u'▄', u'▌', u'▐', u'▀',
    u'α', u'ß', u'Γ', u'π', u'Σ', u'σ', u'µ', u'τ', u'Φ', u'Θ', u'Ω', u'δ', u'∞', u'φ', u'ε', u'∩',
    u'≡', u'±', u'≥', u'≤', u'⌠', u'⌡', u'÷', u'≈', u'°', u'∙', u'·', u'√', u'ⁿ', u'²', u'■', u' ',
};

constexpr std::array<char16_t, 128> kCp866 = {
    u'А', u'Б', u'В', u'Г', u'Д', u'Е', u'Ж', u'З', u'И', u'Й', u'К', u'Л', u'М', u'Н', u'О', u'П',
    u'Р', u'С', u'Т', u'У', u'Ф', u'Х', u'Ц', u'Ч', u'Ш', u'Щ', u'Ъ', u'Ы', u'Ь', u'Э', u'Ю', u'Я',
    u'а', u'б', u'в', u'г', u'д', u'е', u'ж', u'з', u'и', u'й', u'к', u'л', u'м', u'н', u'о', u'п',
    u'░', u'▒', u'▓', u'│', u'┤', u'╡', u'╢', u'╖', u'╕', u'╣', u'║', u'╗', u'╝', u'╜', u'╛', u'┐',
    u'└', u'┴', u'┬', u'├', u'─', u'┼', u'╞', u'╟', u'╚', u'╔', u'╩', u'╦', u'╠', u'═', u'╬', u'╧',
    u'╨', u'╤', u'╥', u'╙', u'╘', u'╒', u'╓', u'╫', u'╪', u'┘', u'┌', u'█', u'▄', u'▌', u'▐', u'▀',
    u'р', u'с', u'т', u'у', u'ф', u'х', u'ц', u'ч', u'ш', u'щ', u'ъ', u'ы', u'ь', u'э', u'ю', u'я',
    u'Ё', u'ё', u'Є', u'є', u'Ї', u'ї', u'Ў', u'ў', u'°', u'∙', u'·', u'√', u'№', u'¤', u'■', u' ',
};

constexpr std::array<char16_t, 128> kCp1251 = {
    u'Ђ', u'Ѓ', u'‚', u'ѓ', u'„', u'…', u'†', u'‡', u'€', u'‰', u'Љ', u'‹', u'Њ', u'Ќ', u'Ћ', u'Џ',
    u'ђ', u'‘', u'’', u'“', u'”', u'•', u'–', u'—', u'�', u'™', u'љ', u'›', u'њ', u'ќ', u'ћ', u'џ',
    u' ', u'Ў', u'ў', u'Ј', u'¤', u'Ґ', u'¦', u'§', u'Ё', u'©', u'Є', u'«', u'¬', u'­', u'®', u'Ї',
    u'°', u'±', u'І', u'і', u'ґ', u'µ', u'¶', u'·', u'ё', u'№', u'є', u'»', u'ј', u'Ѕ', u'ѕ', u'ї',
    u'А', u'Б', u'В', u'Г', u'Д', u'Е', u'Ж', u'З', u'И', u'Й', u'К', u'Л', u'М', u'Н', u'О', u'П',
    u'Р', u'С', u'Т', u'У', u'Ф', u'Х', u'Ц', u'Ч', u'Ш', u'Щ', u'Ъ', u'Ы', u'Ь', u'Э', u'Ю', u'Я',
    u'а', u'б', u'в', u'г', u'д', u'е', u'ж', u'з', u'и', u'й', u'к', u'л', u'м', u'н', u'о', u'п',
    u'р', u'с', u'т', u'у', u'ф', u'х', u'ц', u'ч', u'ш', u'щ', u'ъ', u'ы', u'ь', u'э', u'ю', u'я',
};

const std::array<char16_t, 128>& table(Codepage cp) {
  switch (cp) {
    case Codepage::cp866: return kCp866;
    case Codepage::cp1251: return kCp1251;
    default: return kCp437;
  }
}

void append_utf8(std::string& out, char32_t cp) {
  if (cp < 0x80) {
    out.push_back(static_cast<char>(cp));
  } else if (cp < 0x800) {
    out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
    out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
  } else if (cp < 0x10000) {
    out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
    out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
    out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
  } else {
    out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
    out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
    out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
    out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
  }
}

// Decodes one code point from valid UTF-8; advances i. Returns U+FFFD on error.
char32_t next_cp(std::string_view s, std::size_t& i) {
  auto c = static_cast<unsigned char>(s[i]);
  int len = c < 0x80 ? 1 : (c >> 5) == 0x6 ? 2 : (c >> 4) == 0xE ? 3 : (c >> 3) == 0x1E ? 4 : 0;
  if (len == 0 || i + len > s.size()) { ++i; return 0xFFFD; }
  char32_t cp = len == 1 ? c : len == 2 ? (c & 0x1F) : len == 3 ? (c & 0x0F) : (c & 0x07);
  for (int k = 1; k < len; ++k) cp = (cp << 6) | (static_cast<unsigned char>(s[i + k]) & 0x3F);
  i += len;
  return cp;
}

}  // namespace

std::string_view codepage_name(Codepage cp) {
  switch (cp) {
    case Codepage::utf8: return "utf-8";
    case Codepage::cp437: return "cp437";
    case Codepage::cp866: return "cp866";
    case Codepage::cp1251: return "cp1251";
    case Codepage::cp850: return "cp850";
    case Codepage::gbk: return "gbk";
    case Codepage::cp932: return "cp932";
    case Codepage::cp949: return "cp949";
  }
  return "?";
}

bool is_ascii(std::span<const std::uint8_t> b) {
  for (auto c : b) if (c >= 0x80) return false;
  return true;
}

bool is_valid_utf8(std::span<const std::uint8_t> b) {
  std::size_t i = 0, n = b.size();
  while (i < n) {
    std::uint8_t c = b[i];
    if (c < 0x80) { ++i; continue; }
    std::size_t len;
    char32_t min;
    if ((c & 0xE0) == 0xC0) { len = 2; min = 0x80; }
    else if ((c & 0xF0) == 0xE0) { len = 3; min = 0x800; }
    else if ((c & 0xF8) == 0xF0) { len = 4; min = 0x10000; }
    else return false;
    if (i + len > n) return false;
    char32_t cp = c & (0x7F >> len);
    for (std::size_t k = 1; k < len; ++k) {
      if ((b[i + k] & 0xC0) != 0x80) return false;
      cp = (cp << 6) | (b[i + k] & 0x3F);
    }
    if (cp < min || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) return false;
    i += len;
  }
  return true;
}

std::string decode(std::span<const std::uint8_t> bytes, Codepage cp) {
  std::string out;
  if(cp==Codepage::cp850 || !multibyte_table(cp).empty()) {
    if(!decode_strict(bytes,cp,out)) return {};
    return out;
  }
  if (cp == Codepage::utf8) {
    out.assign(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    return out;
  }
  out.reserve(bytes.size() * 2);
  const auto& t = table(cp);
  for (auto c : bytes) {
    if (c < 0x80) out.push_back(static_cast<char>(c));
    else append_utf8(out, t[c - 0x80]);
  }
  return out;
}

bool encode(std::string_view utf8, Codepage cp, std::string& out) {
  out.clear();
  if(!is_valid_utf8(utf8)) return false;
  if (cp == Codepage::utf8) { out.assign(utf8); return true; }
  const auto multi=multibyte_table(cp);
  if(cp==Codepage::cp850 || !multi.empty()) {
    const auto codes=cp==Codepage::cp850?std::span<const char16_t>(kCp850):multi;
    for(std::size_t i=0;i<utf8.size();) {
      const auto c=next_cp(utf8,i);
      if(c<128) {out.push_back(static_cast<char>(c));continue;}
      const auto at=std::find(codes.begin(),codes.end(),c);
      if(at==codes.end())return false;
      const auto code=static_cast<unsigned>(at-codes.begin());
      if(code>255)out.push_back(static_cast<char>(code>>8));
      out.push_back(static_cast<char>(code&255));
    }
    return true;
  }
  const auto& t = table(cp);
  for (std::size_t i = 0; i < utf8.size();) {
    char32_t c = next_cp(utf8, i);
    if (c < 0x80) { out.push_back(static_cast<char>(c)); continue; }
    bool found = false;
    for (std::size_t k = 0; k < 128; ++k) {
      if (cp == Codepage::cp1251 && k + 0x80 == 0x98) continue;
      if (t[k] == c) { out.push_back(static_cast<char>(0x80 + k)); found = true; break; }
    }
    if (!found) return false;
  }
  return true;
}

std::optional<Codepage> codepage_from_name(std::string_view name) {
  for(const auto cp:{Codepage::utf8,Codepage::cp866,Codepage::cp1251,Codepage::cp437,
                     Codepage::cp850,Codepage::gbk,Codepage::cp932,Codepage::cp949})
    if(codepage_name(cp)==name)return cp;
  return {};
}
bool decode_strict(std::span<const std::uint8_t> bytes,Codepage cp,std::string& out) {
  out.clear();
  if(cp==Codepage::utf8) {
    if(!is_valid_utf8(bytes))return false;
    if(!bytes.empty())out.assign(reinterpret_cast<const char*>(bytes.data()),bytes.size());
    return true;
  }
  const auto multi=multibyte_table(cp);
  for(std::size_t i=0;i<bytes.size();++i) {
    const auto b=bytes[i];char32_t c=b;
    if(!multi.empty()) {
      c=multi[b];
      if(b && !c) {
        if(++i==bytes.size())return false;
        c=multi[(static_cast<unsigned>(b)<<8)|bytes[i]];
        if(!c)return false;
      }
    } else if(cp==Codepage::cp850)c=kCp850[b];
    else if(b>=128) {
      if(cp==Codepage::cp1251 && b==0x98)return false;
      c=table(cp)[b-128];
    }
    append_utf8(out,c);
  }
  return true;
}

namespace {
enum class Script { other,latin,cyrillic,han,kana,hangul,greek };
Script script(char32_t c) {
  if((c>=U'A'&&c<=U'Z') || (c>=U'a'&&c<=U'z') || (c>=0xc0&&c<=0x24f && c!=0xd7 && c!=0xf7))return Script::latin;
  if(c>=0x400 && c<=0x52f)return Script::cyrillic;
  if((c>=0x3400&&c<=0x9fff) || (c>=0xf900&&c<=0xfaff))return Script::han;
  if((c>=0x3040&&c<=0x30ff) || (c>=0xff66&&c<=0xff9f))return Script::kana;
  if((c>=0xac00&&c<=0xd7a3) || (c>=0x3130&&c<=0x318f))return Script::hangul;
  if(c>=0x370&&c<=0x3ff)return Script::greek;
  return Script::other;
}
double plausibility(const std::vector<std::string>& texts,Codepage cp) {
  // Hypotheses tuned on S3 synthetic names; not product norms (O-17).
  constexpr double penalty=0.5, frequency_weight=0.05, accent_threshold=0.34;
  constexpr std::u32string_view russian=U"оеаинтсрвлкмдпуяыьгзбчйхжшюцщэфъё";
  constexpr double frequencies[]={110,85,80,74,67,63,55,47,45,44,35,32,30,28,26,20,19,17,17,16,16,14,12,10,9,7,6,5,4,3,3,0.4,0.4};
  std::array<std::size_t,7> counts{};
  std::size_t total=0,han=0,rare=0,words=0,mixed=0,accents=0,dense=0;
  double ll=0;
  for(const auto& text:texts) {
    std::size_t length=0,accent=0;bool ascii=false,nonascii=false,foreign=false;
    auto word=[&] {
      if(nonascii) {++words;if(ascii&&foreign)++mixed;}
      if(accent) {++accents;if(static_cast<double>(accent)/static_cast<double>(length)>accent_threshold)++dense;}
      length=accent=0;ascii=nonascii=foreign=false;
    };
    for(std::size_t i=0;i<text.size();) {
      auto c=next_cp(text,i);const auto s=script(c);
      if(s==Script::other)word();
      else {++length;if(c<128)ascii=true;else {nonascii=true;if(s==Script::latin)++accent;else foreign=true;}}
      if(c<128)continue;
      ++total;++counts[static_cast<std::size_t>(s)];
      if(s==Script::han) {++han;if(c>0xffff || !std::binary_search(kGb2312Han.begin(),kGb2312Han.end(),c))++rare;}
      if(s==Script::cyrillic) {
        if(c>=U'А'&&c<=U'Я')c+=32;else if(c==U'Ё')c=U'ё';
        const auto at=russian.find(c);const double f=at==russian.npos?0.2:frequencies[at];
        ll+=std::log((f+0.1)/1000);
      }
    }
    word();
  }
  if(!total)return 0;
  auto families=counts;families[0]=0;
  families[static_cast<std::size_t>(Script::han)]+=families[static_cast<std::size_t>(Script::kana)];
  const auto n=static_cast<double>(total);
  double score=static_cast<double>(*std::max_element(families.begin(),families.end()))/n-penalty*static_cast<double>(counts[0])/n;
  if(counts[static_cast<std::size_t>(Script::cyrillic)]==total)score+=frequency_weight*(ll/n+5);
  if(words)score-=penalty*static_cast<double>(mixed)/static_cast<double>(words);
  if(accents)score-=penalty*static_cast<double>(dense)/static_cast<double>(accents);
  if(cp==Codepage::gbk && han)score-=penalty*static_cast<double>(rare)/static_cast<double>(han);
  return score;
}
}
ArchiveEncodingGuess guess_archive_encoding(std::span<const std::span<const std::uint8_t>> names) {
  ArchiveEncodingGuess out;
  std::vector<std::span<const std::uint8_t>> legacy;
  for(const auto raw:names)if(!is_ascii(raw))legacy.push_back(raw);
  out.legacy_count=legacy.size();
  if(std::all_of(legacy.begin(),legacy.end(),[](auto n){return is_valid_utf8(n);})) {
    out.chosen=Codepage::utf8;out.exact=true;return out;
  }
  struct Candidate {Codepage cp;double score;std::vector<std::string> texts;};
  std::vector<Candidate> candidates;
  for(const auto cp:{Codepage::cp866,Codepage::cp1251,Codepage::cp437,Codepage::cp850,Codepage::gbk,Codepage::cp932,Codepage::cp949}) {
    Candidate c{cp,0,{}};bool valid=true;
    for(const auto raw:legacy) {std::string text;if(!decode_strict(raw,cp,text)){valid=false;break;}c.texts.push_back(std::move(text));}
    if(valid) {c.score=plausibility(c.texts,cp);candidates.push_back(std::move(c));}
  }
  std::stable_sort(candidates.begin(),candidates.end(),[](const auto& a,const auto& b){return a.score>b.score;});
  std::vector<std::size_t> distinct;
  for(std::size_t i=0;i<candidates.size();++i)
    if(std::none_of(distinct.begin(),distinct.end(),[&](auto j){return candidates[i].texts==candidates[j].texts;}))distinct.push_back(i);
  if(!distinct.empty()) {
    out.margin=candidates.front().score-(distinct.size()>1?candidates[distinct[1]].score:-1);
    for(const auto i:distinct) {
      if(out.alternatives.size()==4)break;
      auto sample=candidates[i].texts;if(sample.size()>3)sample.resize(3);
      out.alternatives.push_back({candidates[i].cp,std::move(sample)});
    }
  }
  constexpr double ask_margin=0.05; // Hypothesis tuned on S3 synthetic names (O-17).
  out.ask=legacy.size()==1 || distinct.empty() || out.margin<ask_margin;
  if(!out.ask)out.chosen=candidates.front().cp;
  return out;
}

NameGuess guess_name_encoding(std::span<const std::uint8_t> raw) {
  NameGuess g;
  if (is_ascii(raw) || is_valid_utf8(raw)) {
    g.utf8 = decode(raw, Codepage::utf8);
    g.exact = true;
    return g;
  }
  // Score Russian code pages by the share of high bytes that land on letters.
  std::size_t high = 0, cp866_letters = 0, cp1251_letters = 0;
  for (auto c : raw) {
    if (c < 0x80) continue;
    ++high;
    if (c <= 0xAF || (c >= 0xE0 && c <= 0xF1)) ++cp866_letters;
    if (c >= 0xC0 || c == 0xA8 || c == 0xB8) ++cp1251_letters;
  }
  const double s866 = static_cast<double>(cp866_letters) / static_cast<double>(high);
  const double s1251 = static_cast<double>(cp1251_letters) / static_cast<double>(high);
  // Lowercase Cyrillic dominates real names; in CP866 0xE0–0xEF/0xA0–0xAF,
  // in CP1251 0xE0–0xFF. Both tables can claim "all letters" for short names
  // (e.g. CP1251 "мир" = EC E8 F0 is "ьшЁ" in CP866). Natural words contain
  // vowels, so the decoding with more Russian vowels wins the tie.
  if (s866 >= 0.9 && s1251 >= 0.9) {
    auto vowels = [](const std::string& u) {
      // Ё/ё deliberately excluded: CP866 maps F0/F1 to them, which would let
      // byte runs like "ьшЁ" look as vowel-rich as real words.
      static constexpr std::u32string_view kV = U"аеиоуыэюяАЕИОУЫЭЮЯ";
      std::size_t n = 0;
      for (std::size_t i = 0; i < u.size();) {
        if (kV.find(next_cp(u, i)) != std::u32string_view::npos) ++n;
      }
      return n;
    };
    const auto d866 = decode(raw, Codepage::cp866);
    const auto d1251 = decode(raw, Codepage::cp1251);
    const bool pick866 = vowels(d866) >= vowels(d1251);
    g.codepage = pick866 ? Codepage::cp866 : Codepage::cp1251;
    g.utf8 = pick866 ? d866 : d1251;
    g.confidence = 0.6;
    return g;
  }
  if (s866 >= 0.9) {
    g.codepage = Codepage::cp866;
    g.confidence = 0.85;
  } else if (s1251 >= 0.9) {
    g.codepage = Codepage::cp1251;
    g.confidence = 0.8;
  } else {
    g.codepage = Codepage::cp437;  // PKWARE default when nothing else fits
    g.confidence = 0.4;
  }
  g.utf8 = decode(raw, g.codepage);
  return g;
}

std::optional<std::string> decode_preview(std::span<const std::uint8_t> bytes, bool partial) {
  std::string out;
  if (bytes.size() >= 2 && ((bytes[0] == 0xff && bytes[1] == 0xfe) ||
                            (bytes[0] == 0xfe && bytes[1] == 0xff))) {
    const bool le = bytes[0] == 0xff;
    auto unit = [&](std::size_t i) -> char32_t {
      return le ? bytes[i] + (bytes[i + 1] << 8) : (bytes[i] << 8) + bytes[i + 1];
    };
    if (bytes.size() % 2 && !partial) return {};
    for (std::size_t i = 2; i + 1 < bytes.size(); i += 2) {
      auto cp = unit(i);
      if (cp >= 0xd800 && cp <= 0xdbff) {
        i += 2;
        if (i + 1 >= bytes.size()) {
          if (partial) break;
          return {};
        }
        const auto low = unit(i);
        if (low < 0xdc00 || low > 0xdfff) return {};
        cp = 0x10000 + ((cp - 0xd800) << 10) + (low - 0xdc00);
      } else if (cp >= 0xdc00 && cp <= 0xdfff) return {};
      append_utf8(out, cp);
    }
  } else {
    const bool bom = bytes.size() >= 3 && bytes[0] == 0xef && bytes[1] == 0xbb && bytes[2] == 0xbf;
    if (bom) bytes = bytes.subspan(3);
    auto utf8 = bytes;
    if (partial && !bytes.empty()) {
      auto i = bytes.size() - 1;
      while (i && bytes.size() - i < 4 && (bytes[i] & 0xc0) == 0x80) --i;
      const auto lead = bytes[i];
      const std::size_t width = lead < 0xc2 || lead > 0xf4 ? 1 : lead < 0xe0 ? 2 : lead < 0xf0 ? 3 : 4;
      if (bytes.size() - i < width) utf8 = bytes.first(i);
    }
    if (!decode_strict(utf8, Codepage::utf8, out)) {
      if (bom || guess_name_encoding(bytes).codepage != Codepage::cp1251 ||
          !decode_strict(bytes, Codepage::cp1251, out)) return {};
      // A lone high byte or a run of repeated bytes is not evidence of a word.
      bool vowel = false, consonant = false;
      for (std::size_t i = 0; i < out.size();) {
        const auto cp = next_cp(out, i);
        if (std::u32string_view(U"АЕЁИОУЫЭЮЯаеёиоуыэюя").find(cp) != std::u32string_view::npos) vowel = true;
        else if (cp >= U'А' && cp <= U'я') consonant = true;
      }
      if (!vowel || !consonant) return {};
    }
  }
  for (std::size_t i = 0; i < out.size();) {
    const auto cp = next_cp(out, i);
    // Older license texts separate pages with a form feed.
    if ((cp < 32 && cp != '\t' && cp != '\r' && cp != '\n' && cp != '\f') || (cp >= 127 && cp <= 159)) return {};
  }
  return out;
}

std::string repair_cp437_mojibake(std::string_view utf8) {
  std::string bytes;
  if (!encode(utf8, Codepage::cp437, bytes)) return std::string(utf8);
  auto span = std::span<const std::uint8_t>(reinterpret_cast<const std::uint8_t*>(bytes.data()), bytes.size());
  if (is_ascii(span) || !is_valid_utf8(span)) return std::string(utf8);
  return bytes;
}

std::string to_base64(std::span<const std::uint8_t> b) {
  static constexpr char kTbl[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  std::string out;
  out.reserve((b.size() + 2) / 3 * 4);
  std::size_t i = 0;
  for (; i + 2 < b.size(); i += 3) {
    std::uint32_t v = (b[i] << 16) | (b[i + 1] << 8) | b[i + 2];
    out += kTbl[v >> 18]; out += kTbl[(v >> 12) & 63]; out += kTbl[(v >> 6) & 63]; out += kTbl[v & 63];
  }
  if (i + 1 == b.size()) {
    std::uint32_t v = b[i] << 16;
    out += kTbl[v >> 18]; out += kTbl[(v >> 12) & 63]; out += "==";
  } else if (i + 2 == b.size()) {
    std::uint32_t v = (b[i] << 16) | (b[i + 1] << 8);
    out += kTbl[v >> 18]; out += kTbl[(v >> 12) & 63]; out += kTbl[(v >> 6) & 63]; out += '=';
  }
  return out;
}

}  // namespace am::text
