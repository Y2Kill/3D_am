#include <iostream>

#include "am/services/match/image_features.hpp"
#include "lookup_fixture.hpp"

int main(int argc, char** argv) {
  try {
    using namespace lookup_test;
    if (argc < 2) return 2;
    auto path = [](std::string_view s) { return fs::path(std::u8string(s.begin(), s.end())); };
    if (argc == 3 && std::string_view(argv[1]) == "build") {
      am::library::OpenOptions opening;
      opening.capabilities.emplace();
      opening.capabilities->mode = am::repository::StorageMode::full;
      auto catalog = take(am::catalog::Catalog::open(path(argv[2]), opening));
      std::cout << take(am::match::build_features(catalog)) << '\n';
      return 0;
    }
    Fixture world(path(argv[1]));
    J assets = J::array();
    for (const auto* name : {"reference-0.png", "half.jpg"}) {
      std::ifstream f(fs::path(AM_IMAGE_FIXTURES) / name, std::ios::binary);
      const std::string data{std::istreambuf_iterator<char>(f), {}};
      assets.push_back(
          world.import(zip(world.source / (std::string(name) + ".zip"), {{"preview.bin", data}})).at("asset_id"));
    }
    std::cout << J{{"library", world.library.generic_string()}, {"assets", assets}} << '\n';
    return 0;
  } catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
  }
}
