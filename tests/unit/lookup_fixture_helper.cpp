#include <iostream>

#include "lookup_fixture.hpp"

int main(int argc, char** argv) {
  if (argc != 2) return 2;
  try {
    using namespace lookup_test;
    const std::string arg = argv[1];
    Fixture world(fs::path(std::u8string(arg.begin(), arg.end())));
    const auto source = zip(world.source / "original.zip", {{"a.stl", "alpha1234"}, {"b.bin", "beta5678"}});
    const auto result = world.import(source);
    const auto asset = result.at("asset_id").get<std::string>();
    auto path = [](const fs::path& p) {
      const auto s = p.generic_u8string();
      return std::string(s.begin(), s.end());
    };
    std::cout << J{{"library", path(world.library)},
                   {"source", path(source)},
                   {"asset", asset},
                   {"asset_zip", path(world.asset_path(asset))}}
              << '\n';
    return 0;
  } catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
  }
}
