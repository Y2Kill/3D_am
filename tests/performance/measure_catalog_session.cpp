// T-087. Keep cursor preparation, session setup and codec comparison outside request timings.
#include <webp/encode.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <fstream>
#include <iostream>
#include <latch>
#include <random>
#include <thread>

#include "am/application/catalog_session.hpp"

namespace {
using Session = am::application::CatalogSession;
using Json = Session::Document;
using Clock = std::chrono::steady_clock;
namespace fs = std::filesystem;
template <class T>
T require(am::Result<T> r) {
  if (!r) throw std::runtime_error(am::to_log_string(r.error()));
  return std::move(*r);
}
void verify(bool ok) {
  if (!ok) throw std::runtime_error("Measurement invariant failed");
}
double elapsed(Clock::time_point start) {
  return std::chrono::duration<double, std::milli>(Clock::now() - start).count();
}
Json stats(std::vector<double> samples) {
  auto ordered = samples;
  std::sort(ordered.begin(), ordered.end());
  const auto n = ordered.size();
  return {{"samples_ms", std::move(samples)},
          {"median_ms", (ordered[(n - 1) / 2] + ordered[n / 2]) / 2},
          {"p95_ms", ordered[(95 * n + 99) / 100 - 1]}};
}
template <class F>
Json repeat(F f) {
  std::vector<double> samples;
  const auto expected = f();
  for (int i = 0; i < 20; ++i) {
    auto start = Clock::now();
    auto value = f();
    samples.push_back(elapsed(start));
    verify(value == expected);
  }
  return stats(std::move(samples));
}
Json catalog(const fs::path& root) {
  auto session = require(Session::open(root));
  const auto info = require(session.info());
  Json report{{"library", info}};
  std::vector<double> opens;
  for (int i = 0; i < 20; ++i) {
    const auto start = Clock::now();
    auto s = require(Session::open(root));
    opens.push_back(elapsed(start));
    verify(s.library_id() == session.library_id());
  }
  report["open"] = stats(std::move(opens));
  auto q = require(am::catalog::query::parse(""));
  q["sort"] = {{"key", "added"}, {"dir", "desc"}};
  std::vector<std::string> ids, cursors;
  std::string after;
  do {
    cursors.push_back(after);
    const auto page = require(session.page(q, 100, after));
    for (const auto& r : page.at("rows")) ids.push_back(r.at("asset_id").get<std::string>());
    if (page.at("next_cursor").is_null()) break;
    after = page.at("next_cursor").get<std::string>();
  } while (true);
  verify(ids.size() == info.at("count").get<std::size_t>() && ids.size() >= 100);
  const auto middle = cursors.size() / 2;
  for (const auto& [position, index] : std::vector<std::pair<std::string, std::size_t>>{
           {"first", 0}, {"middle", middle}, {"last", cursors.size() - 1}}) {
    auto& row = report["page"][position];
    row = repeat([&] { return require(session.page(q, 100, cursors[index])); });
    row["after"] = cursors[index];
    row["page_index"] = index;
    row["ids"] = Json::array();
    for (std::size_t i = index * 100; i < std::min(ids.size(), index * 100 + 100); ++i) row["ids"].push_back(ids[i]);
  }
  auto contiguous = report.at("page").at("middle").at("ids").get<std::vector<std::string>>();
  verify(contiguous.size() == 100);
  std::mt19937 random(87);
  std::shuffle(ids.begin(), ids.end(), random);
  ids.resize(100);
  report["view"]["page"] = repeat([&] { return require(session.view(contiguous)); });
  report["view"]["random"] = repeat([&] { return require(session.view(ids)); });
  verify(info == require(session.info()));
  return report;
}

Json thumbnails(const fs::path& root, const Json& input) {
  const auto ids = input.at("ids").get<std::vector<std::string>>();
  const int size = input.at("size"), threads = input.at("threads");
  const bool warm = input.at("warm");
  verify(!ids.empty() && threads > 0 && static_cast<std::size_t>(threads) <= ids.size());
  std::vector<Session> readers;
  for (int i = 0; i < threads; ++i) readers.push_back(require(Session::open(root)));
  std::vector<double> samples(ids.size());
  std::vector<std::string> keys(ids.size());
  std::vector<std::size_t> lengths(ids.size());
  std::vector<std::exception_ptr> errors(threads);
  std::atomic_size_t next{0};
  std::latch ready(threads), start(1);
  std::vector<std::jthread> workers;
  for (int t = 0; t < threads; ++t) {
    workers.emplace_back([&, t] {
      ready.count_down();
      start.wait();
      try {
        for (;;) {
          const auto i = next.fetch_add(1);
          if (i >= ids.size()) break;
          const auto then = Clock::now();
          auto image = require(readers[t].thumbnail(ids[i], size));
          samples[i] = elapsed(then);
          verify(image.cache_hit == warm && !image.webp.empty() && !image.pixels.rgba.empty());
          keys[i] = image.key;
          lengths[i] = image.webp.size();
        }
      } catch (...) {
        errors[t] = std::current_exception();
      }
    });
  }
  ready.wait();
  const auto begin = Clock::now();
  start.count_down();
  workers.clear();
  const auto wall = elapsed(begin);
  for (auto& error : errors)
    if (error) std::rethrow_exception(error);
  auto report = stats(std::move(samples));
  report["batch_ms"] = wall;
  report["images_per_second"] = ids.size() * 1000.0 / wall;
  report["keys"] = std::move(keys);
  report["encoded_bytes"] = std::move(lengths);
  return report;
}

Json codecs(const fs::path& dir, const Json& input) {
  Json report = Json::array();
  for (const auto& id : input.at("ids")) {
    std::ifstream stream(dir / id.get<std::string>(), std::ios::binary);
    const std::string bytes{std::istreambuf_iterator<char>(stream), {}};
    auto reduced = require(am::image::reduce(std::as_bytes(std::span(bytes)), input.at("size").get<int>(), {}));
    const auto& r = reduced.pixels;
    const auto encoded = require(am::image::encode_thumbnail(r));
    std::uint8_t* data = nullptr;
    const auto n = WebPEncodeLosslessRGBA(reinterpret_cast<const std::uint8_t*>(r.rgba.data()), r.width, r.height,
                                          r.width * 4, &data);
    WebPFree(data);
    verify(n > 0);
    report.push_back({{"q80", encoded.size()}, {"lossless", n}, {"width", r.width}, {"height", r.height}});
  }
  return report;
}
}  // namespace

int main(int argc, char** argv) {
  try {
    if (argc != 4) return 2;
    const std::string action(argv[1]), path(argv[2]), request(argv[3]);
    const fs::path root(std::u8string(path.begin(), path.end()));
    std::ifstream stream(fs::path(std::u8string(request.begin(), request.end())), std::ios::binary);
    const auto input = Json::parse(stream);
    if (action == "catalog")
      std::cout << catalog(root);
    else if (action == "thumbnails")
      std::cout << thumbnails(root, input);
    else if (action == "codecs")
      std::cout << codecs(root, input);
    else
      return 2;
    return 0;
  } catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
  }
}
