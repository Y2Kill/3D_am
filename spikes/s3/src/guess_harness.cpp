// S3 harness: runs the product heuristic am::text::guess_name_encoding on raw
// names. Input: one hex-encoded name per line. Output per line:
// codepage<TAB>confidence<TAB>exact<TAB>hex(utf8)
#include "am/foundation/text_encoding.hpp"

#include <cstdio>
#include <iostream>
#include <string>
#include <vector>

int main() {
  std::string line;
  while (std::getline(std::cin, line)) {
    if (!line.empty() && line.back() == '\r') line.pop_back();
    std::vector<std::uint8_t> raw;
    for (std::size_t i = 0; i + 1 < line.size(); i += 2) raw.push_back(static_cast<std::uint8_t>(std::stoi(line.substr(i, 2), nullptr, 16)));
    const auto g = am::text::guess_name_encoding(raw);
    std::cout << am::text::codepage_name(g.codepage) << '\t' << g.confidence << '\t' << g.exact << '\t';
    for (unsigned char c : g.utf8) { char b[3]; std::snprintf(b, sizeof b, "%02x", c); std::cout << b; }
    std::cout << '\n';
  }
}
