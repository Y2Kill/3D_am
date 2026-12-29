#pragma once
#include <charconv>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <string_view>

#include "am/foundation/json_text.hpp"

namespace am::archive::wire {
enum Type : std::uint32_t {
  hello = 1,
  open = 2,
  opened = 3,
  extract = 4,
  begin = 5,
  data = 6,
  end = 7,
  done = 8,
  cancel = 9,
  close = 10,
  error = 11
};
inline constexpr std::uint32_t data_limit = 1024 * 1024;
inline constexpr std::uint32_t control_limit = 64 * 1024 * 1024;  // hypothesis, O-17
inline std::string quote(std::string_view s) {
  std::string out = "\"";
  constexpr char hex[] = "0123456789abcdef";
  for (unsigned char c : s) {
    if (c == '"' || c == '\\') {
      out += '\\';
      out += static_cast<char>(c);
    } else if (c < 32) {
      out += "\\u00";
      out += hex[c >> 4];
      out += hex[c & 15];
    } else
      out += static_cast<char>(c);
  }
  return out + '"';
}
struct Json {
  std::string text;
  json::Tree tree;
  explicit Json(std::string s) : text(std::move(s)) {
    json::ParseLimits limits;
    limits.max_bytes = control_limit;
    auto parsed = json::parse_strict(text, limits);
    if (!parsed) throw std::runtime_error("invalid protocol JSON");
    tree = std::move(*parsed);
  }
  const json::Node* find(std::size_t p, std::string_view key) const {
    const auto& parent = tree.nodes.at(p);
    if (parent.kind != json::Kind::object) throw std::runtime_error("expected object");
    const json::Node* found = nullptr;
    for (auto i : parent.children)
      if (tree.nodes[i].edge == key) {
        if (found) throw std::runtime_error("duplicate protocol key");
        found = &tree.nodes[i];
      }
    return found;
  }
  const json::Node& at(std::size_t p, std::string_view key) const {
    const auto* found = find(p, key);
    if (!found) throw std::runtime_error("missing protocol key");
    return *found;
  }
  std::size_t index(const json::Node& n) const { return static_cast<std::size_t>(&n - tree.nodes.data()); }
  std::string string(const json::Node& n) const {
    if (n.kind != json::Kind::string) throw std::runtime_error("expected string");
    return n.decoded;
  }
  std::string str(std::string_view key) const { return string(at(0, key)); }
  std::string_view raw(const json::Node& n) const { return std::string_view(text).substr(n.begin, n.end - n.begin); }
  std::uint64_t number(const json::Node& n) const {
    auto s = n.kind == json::Kind::string ? std::string_view(n.decoded) : raw(n);
    std::uint64_t v = 0;
    auto [p, e] = std::from_chars(s.data(), s.data() + s.size(), v);
    if (e != std::errc{} || p != s.data() + s.size()) throw std::runtime_error("expected uint64");
    return v;
  }
  std::uint64_t num(std::string_view key) const { return number(at(0, key)); }
  bool boolean(const json::Node& n) const {
    if (raw(n) == "true") return true;
    if (raw(n) == "false") return false;
    throw std::runtime_error("expected boolean");
  }
  bool null(const json::Node& n) const { return raw(n) == "null"; }
};
inline Error failure(Errc code, std::string id, std::string detail = {}) {
  return Error::make(code, "Archive host operation failed", std::move(detail)).in("storage.archive").id(std::move(id));
}
}  // namespace am::archive::wire
