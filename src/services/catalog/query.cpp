#include "am/services/catalog/query.hpp"

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cstdio>
#include <limits>
#include <regex>
#include <set>

#include "am/foundation/unicode.hpp"
#include "am/foundation/uuid.hpp"

namespace am::catalog::query {
namespace {
using namespace std::string_view_literals;
using namespace std::chrono;
Error invalid(std::string id = "am.query.invalid_value", std::string detail = {}) {
  return Error::make(Errc::invalid_argument, "Invalid catalog query", std::move(detail))
      .in("services.catalog")
      .id(std::move(id));
}
template <class F>
Result<Json> checked(F operation) {
  try {
    return operation();
  } catch (const Error& e) {
    return e;
  } catch (const std::bad_alloc&) {
    return Error::make(Errc::resource_exhausted, "Query allocation failed").id("am.db.out_of_memory");
  } catch (const std::exception&) {
    return invalid();
  }
}
bool one_of(std::string_view s, std::initializer_list<std::string_view> choices) {
  return std::find(choices.begin(), choices.end(), s) != choices.end();
}
std::string string_value(const Json& j) {
  auto s = j.get<std::string>();
  if (s.empty() || s.find('\0') != s.npos || !unicode::is_valid_utf8(s)) throw invalid();
  return s;
}
std::uint64_t integer(std::string_view s) {
  std::uint64_t n{};
  auto [end, ec] = std::from_chars(s.data(), s.data() + s.size(), n);
  if (ec != std::errc{} || end != s.data() + s.size()) throw invalid();
  return n;
}
std::string quantity(std::string_view s, bool size) {
  std::uint64_t multiplier = 1;
  if (size) {
    for (const auto& [suffix, factor] : {std::pair{"KiB"sv, 1024ULL},
                                         {"MiB", 1048576ULL},
                                         {"GiB", 1073741824ULL},
                                         {"KB", 1000ULL},
                                         {"MB", 1000000ULL},
                                         {"GB", 1000000000ULL},
                                         {"B", 1ULL}}) {
      if (s.ends_with(suffix)) {
        s.remove_suffix(suffix.size());
        multiplier = factor;
        break;
      }
    }
  }
  const auto dot = s.find('.');
  auto n = integer(s.substr(0, dot));
  if (n > UINT64_MAX / multiplier) throw invalid();
  n *= multiplier;
  if (dot != s.npos) {
    auto frac = s.substr(dot + 1);
    if (!size || frac.empty()) throw invalid();
    // Multiply right-to-left to preserve exact decimal fractions of arbitrary length.
    std::uint64_t carry = 0;
    for (auto it = frac.rbegin(); it != frac.rend(); ++it) {
      if (*it < '0' || *it > '9') throw invalid();
      auto product = static_cast<unsigned>(*it - '0') * multiplier + carry;
      if (product % 10) throw invalid();
      carry = product / 10;
    }
    if (carry > UINT64_MAX - n) throw invalid();
    n += carry;
  }
  return std::to_string(n);
}
std::string date_value(std::string_view s) {
  auto digits = [&](std::size_t i, std::size_t len) {
    if (i + len > s.size()) throw invalid();
    return static_cast<int>(integer(s.substr(i, len)));
  };
  if (s.size() < 10 || s[4] != '-' || s[7] != '-') throw invalid();
  year_month_day ymd{year{digits(0, 4)}, month{static_cast<unsigned>(digits(5, 2))},
                     day{static_cast<unsigned>(digits(8, 2))}};
  if (!ymd.ok()) throw invalid();
  if (s.size() == 10) return std::string(s);
  if (s.size() < 20 || s[10] != 'T' || s[13] != ':' || s[16] != ':') throw invalid();
  int h = digits(11, 2), m = digits(14, 2), sec = digits(17, 2);
  if (h > 23 || m > 59 || sec > 59) throw invalid();
  std::size_t pos = 19;
  std::string fraction;
  if (s[pos] == '.') {
    const auto start = ++pos;
    while (pos < s.size() && s[pos] >= '0' && s[pos] <= '9') ++pos;
    if (pos == start) throw invalid();
    fraction = s.substr(start, pos - start);
    while (!fraction.empty() && fraction.back() == '0') fraction.pop_back();
  }
  int offset = 0;
  if (s.substr(pos) != "Z") {
    if (pos + 6 != s.size() || (s[pos] != '+' && s[pos] != '-') || s[pos + 3] != ':') throw invalid();
    const int oh = digits(pos + 1, 2), om = digits(pos + 4, 2);
    if (oh > 23 || om > 59) throw invalid();
    offset = (oh * 60 + om) * (s[pos] == '+' ? 1 : -1);
  }
  const auto moment = sys_days{ymd} + hours{h} + minutes{m - offset} + seconds{sec};
  const auto day_point = floor<days>(moment);
  year_month_day utc{day_point};
  if (int(utc.year()) < 0 || int(utc.year()) > 9999) throw invalid();
  hh_mm_ss time{moment - day_point};
  char out[32];
  std::snprintf(out, sizeof out, "%04d-%02u-%02uT%02d:%02d:%02d", int(utc.year()), unsigned(utc.month()),
                unsigned(utc.day()), int(time.hours().count()), int(time.minutes().count()),
                int(time.seconds().count()));
  return std::string(out) + (fraction.empty() ? "" : "." + fraction) + "Z";
}
const std::set<std::string> simple{"tag", "format", "source", "name", "collection", "health", "review", "attention"};
const std::set<std::string> ranged{"size", "files", "added", "modified"};
void exact_keys(const Json& j, std::initializer_list<std::string_view> keys) {
  if (!j.is_object()) throw invalid();
  for (auto it = j.begin(); it != j.end(); ++it)
    if (!one_of(it.key(), keys)) throw invalid();
}
Json filter(const Json& n) {
  const auto field = string_value(n.at("field")), op = string_value(n.at("op"));
  if (field == "field") {
    exact_keys(n, {"field", "op", "id", "value"});
    const auto id = string_value(n.at("id"));
    if (id.starts_with("user:")) {
      auto uuid = Uuid::parse_canonical(std::string_view(id).substr(5));
      if (!uuid || uuid->version() != 4) throw invalid();
    } else {
      static const std::regex plugin_field(
          R"(^plugin:([a-z0-9]([a-z0-9-]{0,61}[a-z0-9])?)(\.([a-z0-9]([a-z0-9-]{0,61}[a-z0-9])?))+:[a-z][a-z0-9_]*([.-][a-z0-9_]+)*$)");
      auto colon = id.rfind(':');
      if (!id.starts_with("plugin:") || colon < 10 || colon > 103 || id.size() - colon - 1 > 64 ||
          !std::regex_match(id, plugin_field))
        throw invalid();
    }
    if (op == "exists" && !n.contains("value")) return n;
    if (op == "eq" && n.at("value").is_string()) return n;
    throw invalid();
  }
  exact_keys(n, {"field", "op", "value"});
  auto value = n.at("value");
  if (simple.contains(field)) {
    const auto text = string_value(value);
    if (op != "eq" || (field == "attention" && text != "marked") || (field == "review" && text != "pending") ||
        (field == "health" && !one_of(text, {"ok", "warn", "corrupt", "unsupported", "missing"})))
      throw invalid();
  } else if (field == "category") {
    if (op != "eq" || !value.is_array() || value.empty()) throw invalid();
    for (const auto& part : value) string_value(part);
  } else if (ranged.contains(field)) {
    auto convert = [&](const Json& v) {
      const auto text = string_value(v);
      return field == "added" || field == "modified" ? date_value(text) : quantity(text, field == "size");
    };
    if (op == "between") {
      if (!value.is_array() || value.size() != 2) throw invalid();
      value = Json::array({convert(value[0]), convert(value[1])});
    } else {
      if (!one_of(op, {"lt", "le", "eq", "gt", "ge"})) throw invalid();
      value = convert(value);
    }
  } else
    throw invalid();
  return Json{{"field", field}, {"op", op}, {"value", value}};
}
Json canon(const Json& n, unsigned depth, unsigned& nodes, int& version) {
  if (depth > 8 || ++nodes > 256) throw invalid("am.query.too_complex");
  if (n.contains("field")) {
    auto leaf = filter(n);
    if (leaf.at("field") == "review") version = std::max(version, 2);
    if (leaf.at("field") == "attention") version = 3;
    return leaf;
  }
  if (!n.is_object() || n.size() != 1) throw invalid();
  auto it = n.begin();
  const auto& k = it.key();
  const auto& v = it.value();
  if (k == "word" || k == "phrase") {
    string_value(v);
    return n;
  }
  if (k == "not") {
    auto child = canon(v, depth + 1, nodes, version);
    if (child.contains("not")) return child.at("not");
    return Json{{k, child}};
  }
  if ((k != "all" && k != "any") || !v.is_array() || (k == "any" && v.empty())) throw invalid();
  auto children = Json::array();
  for (const auto& element : v) {
    auto child = canon(element, depth + 1, nodes, version);
    if (child.contains(k))
      for (const auto& part : child.at(k)) children.push_back(part);
    else
      children.push_back(std::move(child));
  }
  if (children.size() == 1) return children[0];
  return Json{{k, children}};
}
bool positive(const Json& n, bool neg = false) {
  if (n.contains("word") || n.contains("phrase")) return !neg;
  if (n.contains("not")) return positive(n.at("not"), !neg);
  for (auto k : {"all", "any"})
    if (n.contains(k))
      for (const auto& child : n.at(k))
        if (positive(child, neg)) return true;
  return false;
}
Json normalized(const Json& q) {
  exact_keys(q, {"v", "where", "trash", "scope", "sort"});
  if (!q.at("v").is_number_integer() || (q.at("v") != 1 && q.at("v") != 2 && q.at("v") != 3)) throw invalid();
  unsigned nodes = 0;
  int version = 1;
  auto where = q.at("where").is_null() ? Json(nullptr) : canon(q.at("where"), 1, nodes, version);
  if (q.at("v") < version) throw invalid();
  if (where.contains("all") && where.at("all").empty()) where = nullptr;
  const auto scope = q.value("scope", std::string("library")), trash = q.value("trash", std::string("exclude"));
  if (!one_of(scope, {"library", "all"}) || !one_of(trash, {"exclude", "only", "include"})) throw invalid();
  const bool ranked = positive(where);
  auto sort = q.value("sort", Json{{"key", ranked ? "relevance" : "added"}, {"dir", "desc"}});
  exact_keys(sort, {"key", "dir"});
  if (!one_of(string_value(sort.at("key")), {"title", "size", "files", "added", "modified", "relevance"}) ||
      !one_of(string_value(sort.at("dir")), {"asc", "desc"}))
    throw invalid();
  if (sort.at("key") == "relevance" && !ranked) sort = {{"key", "added"}, {"dir", "desc"}};
  return Json{{"v", version}, {"where", where}, {"scope", scope}, {"trash", trash}, {"sort", sort}};
}

bool space(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; }
struct Parser {
  std::string_view s;
  std::size_t i = 0;
  std::string trash = "exclude";
  bool had_trash = false, top_or = false;
  unsigned nodes = 0;
  [[noreturn]] void fail(std::size_t pos, std::string id = "am.query.parse_error") const {
    std::size_t cp = 0;
    for (unsigned char ch : s.substr(0, pos))
      if ((ch & 0xc0) != 0x80) ++cp;
    throw invalid(std::move(id), std::to_string(cp));
  }
  void skip() {
    while (i < s.size() && space(s[i])) ++i;
  }
  bool boundary(std::size_t j) const { return j >= s.size() || space(s[j]) || s[j] == '(' || s[j] == ')'; }
  // Only uppercase words are operators: "and" and "not" are common in titles.
  bool is_word(std::string_view w) const { return s.substr(i, w.size()) == w && boundary(i + w.size()); }
  bool is_or() const { return is_word("OR"); }
  std::string quoted() {
    auto start = i++;
    std::string out;
    while (i < s.size()) {
      auto c = s[i++];
      if (c == '"') return out;
      if (c == '\\') {
        if (i == s.size() || (s[i] != '"' && s[i] != '\\')) fail(i - 1);
        c = s[i++];
      }
      out += c;
    }
    fail(start);
  }
  Json atom(unsigned depth, bool top) {
    skip();
    // Nesting of parentheses and lexical tokens also needs a bound before building the AST.
    // Canonical validation below checks the actual limits of eight AST levels and 256 nodes.
    if (depth > 16 || ++nodes > 512) fail(i, "am.query.too_complex");
    auto start = i;
    if (i == s.size() || s[i] == ')' || is_or() || is_word("AND")) fail(i);
    // NOT is another spelling of the leading minus and binds to one condition.
    if (s[i] == '-' || is_word("NOT")) {
      i += s[i] == '-' ? 1 : 3;
      return Json{{"not", atom(depth + 1, false)}};
    }
    if (s[i] == '(') {
      ++i;
      auto n = expr(depth + 1, false);
      skip();
      if (i == s.size() || s[i++] != ')') fail(start);
      return n;
    }
    if (s[i] == '"') {
      auto value = quoted();
      if (value.empty() || !boundary(i)) fail(start);
      return Json{{"phrase", value}};
    }
    auto first = i;
    while (!boundary(i) && s[i] != ':' && s[i] != '"') ++i;
    std::string key(s.substr(first, i - first));
    if (i >= s.size() || s[i] != ':') {
      if (key.empty() || !boundary(i)) fail(start);
      return Json{{"word", key}};
    }
    ++i;
    if (key == "cat") key = "category";
    if (key == "src") key = "source";
    if (!simple.contains(key) && !ranged.contains(key) && !one_of(key, {"category", "field", "in", "trash"})) {
      while (!boundary(i)) {
        if (s[i] == '"') fail(i);
        ++i;
      }
      return Json{{"word", std::string(s.substr(start, i - start))}};
    }
    std::string val;
    const bool quoted_value = i < s.size() && s[i] == '"';
    if (quoted_value)
      val = quoted();
    else {
      auto begin = i;
      while (!boundary(i)) {
        if (s[i] == '"') fail(i);
        ++i;
      }
      val = s.substr(begin, i - begin);
    }
    if (val.empty() || !boundary(i) || (!quoted_value && (val.front() == '-' || val == "OR")))
      fail(start, "am.query.invalid_value");
    if (key == "in" || key == "trash") {
      if ((key == "in" && val != "trash") || (key == "trash" && val != "include"))
        fail(start, "am.query.invalid_value");
      if (!top || had_trash || top_or) fail(start);
      had_trash = true;
      trash = key == "in" ? "only" : "include";
      return nullptr;
    }
    Json node{{"field", key}, {"op", "eq"}, {"value", val}};
    if (key == "category") {
      Json path = Json::array();
      std::string part;
      for (std::size_t j = 0; j < val.size(); ++j) {
        if (val[j] == '/') {
          path.push_back(part);
          part.clear();
        } else if (val[j] == '\\' && j + 1 < val.size() && (val[j + 1] == '/' || val[j + 1] == '\\'))
          part += val[++j];
        else
          part += val[j];
      }
      path.push_back(part);
      node["value"] = path;
    } else if (key == "field") {
      auto eq = val.find('=');
      node["id"] = val.substr(0, eq);
      if (eq == val.npos) {
        node["op"] = "exists";
        node.erase("value");
      } else
        node["value"] = val.substr(eq + 1);
    } else if (ranged.contains(key)) {
      auto range = val.find("..");
      if (range != val.npos) {
        node["op"] = "between";
        node["value"] = Json::array({val.substr(0, range), val.substr(range + 2)});
      } else
        for (auto [symbol, op] : {std::pair{">="sv, "ge"}, {"<=", "le"}, {">", "gt"}, {"<", "lt"}, {"=", "eq"}})
          if (val.starts_with(symbol)) {
            node["value"] = val.substr(symbol.size());
            node["op"] = op;
            break;
          }
    }
    try {
      return filter(node);
    } catch (const Error&) {
      fail(start, "am.query.invalid_value");
    }
  }
  Json conjunction(unsigned depth, bool top) {
    auto children = Json::array();
    for (;;) {
      auto n = atom(depth, top);
      if (!n.is_null()) children.push_back(std::move(n));
      skip();
      if (i == s.size() || s[i] == ')' || is_or()) break;
      if (is_word("AND")) i += 3;  // Adjacent conditions already mean the same.
    }
    if (children.size() == 1) return children[0];
    return Json{{"all", children}};
  }
  Json expr(unsigned depth, bool top) {
    auto left = conjunction(depth, top);
    if (!is_or()) return left;
    auto terms = Json::array({left});
    while (is_or()) {
      if (top && had_trash) fail(i);
      if (top) top_or = true;
      i += 2;
      terms.push_back(conjunction(depth, false));
    }
    return Json{{"any", terms}};
  }
};
std::string quote(std::string_view s) {
  std::string out = "\"";
  for (char c : s) {
    if (c == '"' || c == '\\') out += '\\';
    out += c;
  }
  return out + '"';
}
bool needs_quote(std::string_view s) {
  return s.empty() || s.front() == '-' || s == "OR" || s.find_first_of(" \t\r\n\"()") != s.npos;
}
std::string render(const Json& n, int outer) {
  if (n.is_null()) return {};
  if (n.contains("word")) return n.at("word").get<std::string>();
  if (n.contains("phrase")) return quote(n.at("phrase").get<std::string>());
  if (n.contains("not")) return "-" + render(n.at("not"), 3);
  for (auto key : {"all", "any"})
    if (n.contains(key)) {
      const int precedence = std::string_view(key) == "any" ? 1 : 2;
      std::string result;
      for (const auto& child : n.at(key)) {
        if (!result.empty()) result += precedence == 1 ? " OR " : " ";
        result += render(child, precedence);
      }
      return precedence < outer ? "(" + result + ")" : result;
    }
  auto key = n.at("field").get<std::string>(), op = n.at("op").get<std::string>();
  std::string value;
  if (key == "category") {
    for (const auto& part : n.at("value")) {
      if (!value.empty()) value += '/';
      for (char c : part.get_ref<const std::string&>()) {
        if (c == '/' || c == '\\') value += '\\';
        value += c;
      }
    }
  } else if (key == "field") {
    value = n.at("id").get<std::string>();
    if (op == "eq") value += "=" + n.at("value").get<std::string>();
  } else if (op == "between")
    value = n.at("value")[0].get<std::string>() + ".." + n.at("value")[1].get<std::string>();
  else {
    if (op == "gt")
      value = ">";
    else if (op == "ge")
      value = ">=";
    else if (op == "lt")
      value = "<";
    else if (op == "le")
      value = "<=";
    value += n.at("value").get_ref<const std::string&>();
  }
  return key + ":" + (needs_quote(value) ? quote(value) : value);
}
}  // namespace
Result<Json> normalize(const Json& q) {
  return checked([&] { return normalized(q); });
}
Result<Json> parse(std::string_view text) {
  return checked([&] {
    if (!unicode::is_valid_utf8(text)) throw invalid("am.query.parse_error");
    Parser parser{text};
    parser.skip();
    Json where = nullptr;
    if (parser.i < text.size()) where = parser.expr(1, true);
    if (parser.i != text.size()) parser.fail(parser.i);
    return normalized(Json{{"v", 3}, {"where", where}, {"trash", parser.trash}});
  });
}
Result<Json> print(const Json& q) {
  return checked([&] {
    auto query = normalized(q);
    auto text = render(query.at("where"), query.at("trash") == "exclude" ? 0 : 2);
    if (query.at("trash") != "exclude") {
      if (!text.empty()) text += ' ';
      text += query.at("trash") == "only" ? "in:trash" : "trash:include";
    }
    auto parsed = parse(text);
    bool expressible = parsed && *parsed == query;
    return Json{{"query", query}, {"text", expressible ? Json(text) : Json(nullptr)}, {"expressible", expressible}};
  });
}
}  // namespace am::catalog::query
