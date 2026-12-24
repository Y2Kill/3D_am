#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>

#include "am/services/catalog/query.hpp"

namespace {
namespace query = am::catalog::query;
using Json = query::Json;
using Clock = std::chrono::steady_clock;
template <class T>
T require(am::Result<T> r) {
  if (!r) throw std::runtime_error(am::to_log_string(r.error()));
  return std::move(r).value();
}
struct Case {
  std::string name, text, sort;
  std::vector<std::string> facets{};
  bool count = false;
  std::string after{};
};
Json run(query::Service& service, const Json& q, const Case& c) {
  if (c.count) return require(service.count(q));
  if (!c.facets.empty()) return require(service.facets(q, c.facets));
  return require(service.page(q, 100, c.after));
}
Json stats(std::vector<double> samples) {
  Json out{{"samples_ms", samples}};
  std::sort(samples.begin(), samples.end());
  out["median_ms"] = (samples[9] + samples[10]) / 2.0;
  out["p95_ms"] = samples[18];
  return out;
}
void save(const std::filesystem::path& path, const Json& report) {
  std::ofstream stream(path, std::ios::binary);
  stream << report.dump(2) << '\n';
  if (!stream) throw std::runtime_error("Could not save measurement");
}
// Walk real cursors outside the timed intervals, then narrow the final block to a page.
std::string last_cursor(query::Service& service, const Json& q) {
  std::string cursor;
  for (int limit : {1000, 100}) {
    for (;;) {
      auto page = require(service.page(q, limit, cursor));
      if (page.at("next_cursor").is_null()) break;
      cursor = page.at("next_cursor").get<std::string>();
    }
  }
  return cursor;
}

void plans(query::Service& service, const std::filesystem::path& output, bool measure_trash) {
  Json report;
  if (measure_trash) {
    auto q = require(query::parse(""));
    for (auto mode : {"include", "only"}) {
      q["trash"] = mode;
      auto totals = require(service.count(q));
      report[mode]["assets"] = totals.at("count");
      report[mode]["index_generation"] = totals.at("index_generation");
    }
  }
  for (std::string key : {"title", "added", "modified", "size", "files", "relevance"}) {
    if (measure_trash && key == "relevance") continue;
    auto q = require(query::parse(key == "relevance" ? "Model" : ""));
    q["sort"] = {{"key", key}, {"dir", key == "title" ? "asc" : "desc"}};
    for (std::string trash : {measure_trash ? "include" : "exclude", "only"}) {
      if (trash == "only" && key == "relevance") continue;
      q["trash"] = trash;
      auto& entry = report[trash][key];
      for (std::string position : {"first", "last"}) {
        auto cursor = position == "first" ? std::string{} : last_cursor(service, q);
        Json first;
        if (measure_trash) {
          const auto begin = Clock::now();
          first = require(service.page(q, 100, cursor));
          entry[position]["first_ms"] = std::chrono::duration<double, std::milli>(Clock::now() - begin).count();
          if (first.at("index_generation") != report[trash]["index_generation"])
            throw std::runtime_error("Index changed during measurement");
        }
        query::Execution exec;
        exec.on_page_plan = [&](const auto& details) { entry[position]["ranges"].push_back(details); };
        const auto page = require(service.page(q, 100, cursor, exec));
        entry[position]["rows"] = page.at("rows").size();
        entry[position]["has_cursor"] = !cursor.empty();
        if (position == "last" && !page.at("next_cursor").is_null())
          throw std::runtime_error("Expected the last page");
        if (measure_trash && first != page) throw std::runtime_error("Page changed during plan capture");
        if (measure_trash || trash == "only") {
          std::vector<double> samples;
          for (int i = 0; i < 20; ++i) {
            const auto begin = Clock::now();
            auto result = require(service.page(q, 100, cursor));
            samples.push_back(std::chrono::duration<double, std::milli>(Clock::now() - begin).count());
            if (result != page) throw std::runtime_error("Trash page changed");
          }
          entry[position]["warm"] = stats(std::move(samples));
        }
      }
      save(output, report);
    }
  }
}
}  // namespace
int main(int argc, char** argv) {
  try {
    const bool review = argc == 4 && std::string_view(argv[3]) == "--review";
    const bool trash_plans = argc == 4 && std::string_view(argv[3]) == "--trash-plans";
    if (argc != 3 && !review && !trash_plans && !(argc == 4 && std::string_view(argv[3]) == "--plans"))
      throw std::runtime_error("Usage: am_measure_catalog_query LIBRARY RESULT.json [--plans|--trash-plans|--review]");
    const std::string root_arg(argv[1]), result_arg(argv[2]);
    const std::filesystem::path root{std::u8string(root_arg.begin(), root_arg.end())};
    const std::filesystem::path output{std::u8string(result_arg.begin(), result_arg.end())};
    auto service = require(query::Service::open(root));
    if (argc == 4 && !review) {
      plans(service, output, trash_plans);
      return 0;
    }
    auto all = require(query::parse(""));
    all["trash"] = "include";
    auto population = require(service.count(all));
    const auto generation = population.at("index_generation");
    Json report{{"profile", "query-v1"},
                {"assets", population.at("count")},
                {"index_generation", generation},
                {"cache", "uncontrolled OS cache; fresh/reused service connection"},
                {"repetitions", 20},
                {"p95_method", "nearest-rank"},
                {"cases", Json::object()}};
    std::vector<Case> cases;
    if (review) {
      const std::vector<std::string> facets{"tag", "format", "category", "source", "health", "review"};
      cases = {{"page", "", ""}, {"count", "", "", {}, true}, {"facets", "", "", facets},
               {"pending_page", "review:pending", ""}, {"pending_count", "review:pending", "", {}, true},
               {"pending_facets", "review:pending", "", facets}};
    } else {
      for (auto key : {"title", "added", "modified", "size", "files", "relevance"})
        cases.push_back({"sort_" + std::string(key), std::string_view(key) == "relevance" ? "Model" : "", key});
      auto title = require(query::parse(""));
      title["sort"] = {{"key", "title"}, {"dir", "asc"}};
      Case last{"late_title_page", "", "title"};
      last.after = last_cursor(service, title);
      cases.push_back(last);
      cases.push_back({"common_word", "Model", ""});
      cases.push_back({"rare_word", "99998", ""});
      cases.push_back({"trigram", "name:file_3.stl", ""});
      cases.push_back({"tag_facet", "", "", {"tag"}});
      cases.push_back({"format_facet", "", "", {"format"}});
      cases.push_back({"three_conditions", "format:stl files:>2 -tag:\"Model 0\"", ""});
      cases.push_back({"count", "", "", {}, true});
      cases.push_back({"four_facets", "", "", {"tag", "format", "category", "source"}});
    }
    for (const auto& c : cases) {
      auto q = require(query::parse(c.text));
      if (!c.sort.empty()) q["sort"] = {{"key", c.sort}, {"dir", c.sort == "title" ? "asc" : "desc"}};
      Json entry{{"query", q}, {"facets", c.facets}};
      for (bool cold : {false, true}) {
        std::vector<double> samples;
        if (!cold) (void)run(service, q, c);
        for (unsigned i = 0; i < 20; ++i) {
          std::optional<query::Service> fresh;
          if (cold) fresh.emplace(require(query::Service::open(root)));
          auto begin = Clock::now();
          auto result = run(cold ? *fresh : service, q, c);
          samples.push_back(std::chrono::duration<double, std::milli>(Clock::now() - begin).count());
          if (result.at("index_generation") != generation) throw std::runtime_error("Index changed during measurement");
          if (result.contains("rows")) entry["rows"] = result.at("rows").size();
          if (result.contains("count")) entry["count"] = result.at("count");
          if (result.contains("facets"))
            for (auto& [field, values] : result.at("facets").items()) entry["returned_values"][field] = values.size();
        }
        entry[cold ? "first_after_open" : "warm"] = stats(std::move(samples));
        std::cerr << c.name << (cold ? " first" : " warm") << " measured\n";
      }
      report["cases"][c.name] = entry;
      save(output, report);
    }
    return 0;
  } catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
  }
}
