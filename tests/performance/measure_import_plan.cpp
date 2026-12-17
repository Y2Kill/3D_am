// Measure exactly the read-only preflight of import run, without opening a library.
#include <filesystem>
#include <iostream>
#include <string>

#include "am/services/import/run.hpp"

int main(int argc, char** argv) {
  if (argc != 3) {
    std::cerr << "Usage: am_measure_import_plan PLAN LIBRARY\n";
    return 2;
  }
  const auto path = [](std::string text) {
    return std::filesystem::path(std::u8string(text.begin(), text.end()));
  };
  const auto validated = am::import::validate_run_plan(path(argv[1]), path(argv[2]));
  if (!validated) {
    std::cout << am::import::PlanJson{{"error", {{"message_id", validated.error().message_id}}}} << '\n';
    return validated.error().code == am::Errc::invalid_argument ? 2 : 4;
  }
  std::cout << "{\"validated\":true}\n";
}
