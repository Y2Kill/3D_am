#include <iostream>

#include "../performance/gen_library/plan.hpp"
#include "am/application/catalog_session.hpp"

int main(int argc, char** argv) {
  try {
    if (argc < 3) return 2;
    const std::string arg = argv[2];
    const auto root = std::filesystem::path(std::u8string(arg.begin(), arg.end()));
    const std::string_view action(argv[1]);
    if (action == "values") {
      using Clock = std::chrono::steady_clock;
      auto reader = perf::take(am::catalog::query::Service::open(root));
      std::map<std::string, std::vector<double>> samples;
      for (int i = 0; i < 20; ++i) {
        auto started = Clock::now();
        auto values = perf::take(reader.editor_values());
        auto record = [&](std::string name) {
          samples[name].push_back(std::chrono::duration<double, std::milli>(Clock::now() - started).count());
        };
        record("load");
        for (const auto* prefix : {"m", "mo", "mod"}) {
          started = Clock::now();
          perf::take(values.filter(false, prefix, 20));
          perf::take(values.filter(true, prefix, 20));
          record(prefix);
        }
      }
      for (auto& [key, data] : samples) {
        std::sort(data.begin(), data.end());
        std::cout << key << " median ms " << (data[9] + data[10]) / 2 << std::endl;
      }
      return 0;
    }
    if (action == "rebuild") {
      auto catalog = perf::take(am::catalog::Catalog::open(root, perf::options(true)));
      perf::take(catalog.indexer().rebuild());
      return 0;
    }
    auto session = perf::take(am::application::CatalogSession::open(root));
    if (action == "memory" && argc == 4) {
      auto a = perf::take(session.thumbnail(argv[3], 256));
      auto b = perf::take(session.thumbnail(argv[3], 256));
      return a.cache_hit || !b.cache_hit || a.webp.empty() || a.webp != b.webp ? 1 : 0;
    }
    if (action != "reader") return 2;
    const auto q = perf::take(am::catalog::query::parse(""));
    const auto info = perf::take(session.info());
    const auto page = perf::take(session.page(q, 1));
    const auto cursor = page.at("next_cursor").get<std::string>();
    std::cout << info << std::endl;
    std::string signal;
    if (!std::getline(std::cin, signal) || signal != "rebuilt") return 2;
    auto stale = session.page(q, 1, cursor);
    if (stale || stale.error().message_id != "am.query.cursor_stale") return 1;
    std::cout << perf::take(session.info()) << std::endl;
    return 0;
  } catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
  }
}
