#include <iostream>
#include <random>

#include "am/services/match/image_features.hpp"
#include "lookup_fixture.hpp"

namespace {
using namespace lookup_test;
void print_hash(const am::image::Features& features) {
  std::cout << features.status << ' ' << features.w << ' ' << features.h << ' ' << features.phash << ' '
            << features.dhash << '\n';
}
// Each line is compared against the previous binary, not just a distance threshold.
void hashes() {
  for (const auto* name : {"reference-0.png", "reference-1.png", "reference-2.png", "base.jpg", "base.bmp",
                           "base.tga", "base.webp", "half.jpg", "crop.png", "animated.gif", "gif-first.png",
                           "corrupt.jpg", "truncated.png", "unsupported.psd", "unsupported.tiff",
                           "reference-0.rgba", "reference-1.rgba", "reference-2.rgba"}) {
    std::ifstream input(fs::path(AM_IMAGE_FIXTURES) / name, std::ios::binary);
    if (!input) throw std::runtime_error("Missing image fixture");
    const std::string data{std::istreambuf_iterator<char>(input), {}};
    const auto bytes = std::as_bytes(std::span(data));
    std::cout << name << ' ';
    print_hash(std::string_view(name).ends_with(".rgba") ? take(am::image::hash_rgba(bytes, 128, 96))
                                                         : take(am::image::decode(bytes)));
    if (std::string_view(name) == "reference-0.png") {
      for (int i = 0; i < 130; ++i) {
        const auto tagged = data + std::to_string(i);
        std::cout << "batch " << i << ' ';
        print_hash(take(am::image::decode(std::as_bytes(std::span(tagged)))));
      }
    }
  }
  for (auto value : {std::byte{0}, std::byte{255}}) {
    const std::vector<std::byte> pixels(32 * 32 * 4, value);
    print_hash(take(am::image::hash_rgba(pixels, 32, 32)));
  }
  std::mt19937 rng(63);
  for (int n = 0; n < 10000; ++n) {
    const int w = 1 + n % 100, h = 1 + n / 100;
    std::vector<std::byte> rgba(static_cast<std::size_t>(w * h * 4));
    for (auto& channel : rgba) channel = static_cast<std::byte>(rng() & 255);
    if (n % 17 == 0)
      for (std::size_t a = 3; a < rgba.size(); a += 4) rgba[a] = std::byte{0};
    std::cout << "case " << n << ' ';
    print_hash(take(am::image::hash_rgba(rgba, w, h)));
  }
}
}  // namespace

int main(int argc, char** argv) {
  try {
    using namespace lookup_test;
    if (argc < 2) return 2;
    if (argc == 2 && std::string_view(argv[1]) == "hashes") {
      hashes();
      return 0;
    }
    if (argc == 4 && std::string_view(argv[1]) == "rgba") {
      const int w = std::stoi(argv[2]), h = std::stoi(argv[3]);
      if (w <= 0 || h <= 0 || std::uint64_t(w) * std::uint64_t(h) > 100000000) return 2;
      std::vector<std::byte> rgba(static_cast<std::size_t>(w) * h * 4, std::byte{0xff});
      print_hash(take(am::image::hash_rgba(rgba, w, h)));
      return 0;
    }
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
