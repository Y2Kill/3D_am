#include "plan.hpp"

#include <iostream>

namespace {
using namespace perf;

Json sync_once(const fs::path& root) {
  auto catalog = take(am::catalog::Catalog::open(root, options(true), {}, am::catalog::IndexPass::sync));
  const auto& opened = catalog.open_report();
  if (opened.rebuild || !opened.sync || opened.previous_session_unclosed || !opened.warnings.empty())
    throw std::runtime_error("Expected a clean sync without rebuilding or recovery");
  const auto& s = *opened.sync;
  if (!s.missing.empty() || !s.skipped.empty() || !s.ignored.empty() || s.full || s.added)
    throw std::runtime_error("Unexpected library changes during sync");
  return {{"updated", s.updated}, {"unchanged", s.unchanged}};
}

Json verify_full(const fs::path& root) {
  auto catalog = take(am::catalog::Catalog::open(root, options(true)));
  if (catalog.open_report().rebuild || !catalog.open_report().warnings.empty())
    throw std::runtime_error("Unexpected index rebuild or warning during verification");
  am::catalog::LibraryVerifyOptions check;
  check.level = am::catalog::LibraryVerifyLevel::full;
  check.include_trash = true;
  const auto r = take(catalog.verify(check));
  if (r.database_failed || r.cancelled || !r.skipped.empty() || !r.ignored.empty() ||
      !r.warnings.empty() || r.checked != r.total || r.ok != r.total)
    throw std::runtime_error("Full verification failed");
  return {{"total", r.total}, {"checked", r.checked}, {"ok", r.ok}};
}
} // namespace

int main(int argc, char** argv) {
  try {
    if (argc != 3 || std::string_view(argv[1]) != "--assume-capabilities")
      throw std::runtime_error("Usage: am_store_check --assume-capabilities SYNTHETIC_LIBRARY");
    const std::filesystem::path root(argv[2]);
    auto descriptor = root;
    descriptor += ".gen.json";
    if (!std::filesystem::is_regular_file(descriptor))
      throw std::runtime_error("Missing generation descriptor");
    perf::Json result{{"assume_capabilities", true}};
    result["first"] = sync_once(root);
    result["second"] = sync_once(root);
    result["verify"] = verify_full(root);
    std::cout << result.dump() << '\n';
    return 0;
  } catch (const std::exception& e) {
    std::cerr << "am_store_check: " << e.what() << '\n';
    return 1;
  }
}
