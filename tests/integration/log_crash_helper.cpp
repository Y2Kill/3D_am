#include <iostream>

#include "am/application/logging.hpp"
int main(int argc, char** argv) {
  if (argc != 2 && argc != 3) return 2;
  am::application::LoggingOptions options;
  const auto value = std::string_view(argv[1]);
  options.directory = std::filesystem::path(std::u8string(value.begin(), value.end()));
  const std::string_view mode = argc == 3 ? argv[2] : "";
  if (mode == "diagnostic") {
    am::application::DiagnosticOptions request;
    request.output = options.directory / "unfinished.zip";
    request.before_publish = [](const auto&) {
      std::cout << "READY" << std::endl;
      std::cin.get();
    };
    return am::application::export_diagnostics(request) ? 0 : 4;
  }
  if (mode == "quota") options.max_total_bytes = 1;
  if (mode == "clean") {
    options.max_total_files = 3;
    options.before_remove = [first = true](const auto&) mutable -> am::Result<void> {
      if (first) {
        first = false;
        std::cout << "READY" << std::endl;
        std::cin.get();
      }
      return {};
    };
  }
  if (mode == "rotate") options.max_file_bytes = 128;
  auto sink = am::application::open_file_log(options);
  if (!sink) return 4;
  if (mode == "quota" || mode == "clean") return 0;
  if (mode == "rotate") AM_LOG(error, "test", "rotated.test", "Rotate before waiting");
  AM_LOG(error, "test", "crash.test", "Error before abrupt termination");
  std::cout << "READY" << std::endl;
  std::cin.get();
  return 0;
}
