// Independent before/after processes for T-064. Only the test driver fixes the scan clock.
#include <chrono>
#include <filesystem>
#include <iostream>
#include <string>

#include "am/application/import_service.hpp"

namespace {
using Json = am::import::PlanJson;
std::filesystem::path path(const std::string& utf8) {
  return std::filesystem::path(std::u8string(utf8.begin(), utf8.end()));
}
int failure(const am::Error& error) {
  std::cout << Json{{"message_id", error.message_id}, {"detail", error.ctx.detail}} << '\n';
  return 2;
}
}  // namespace

int main() {
  const auto input = Json::parse(std::cin);
  if (input.contains("model")) {
    auto parsed = am::import::parse_plan(input.at("model").dump());
    if (!parsed) return failure(parsed.error());
    const auto bytes = am::import::serialize_plan(*parsed);
    if (bytes.empty()) return 1;
    // Transport the bytes as a JSON string to avoid text mode newline conversion.
    std::cout << Json{{"bytes", bytes}} << '\n';
    return 0;
  }

  am::import::ScanRequest request;
  auto profile = am::application::load_import_profile(input.at("profile").get<std::string>());
  if (!profile) return failure(profile.error());
  request.profile = std::move(*profile);
  for (const auto& root : input.at("roots")) request.roots.push_back(path(root.get<std::string>()));
  if (input.contains("library")) request.library = path(input.at("library").get<std::string>());
  request.hash_inputs = input.at("hash").get<bool>();
  request.skip_identical = input.at("skip_identical").get<bool>();
  request.single_candidate = input.at("single").get<bool>();
  request.hooks.clock = [] { return std::chrono::system_clock::time_point(std::chrono::seconds(1797120000)); };
  auto result = am::application::scan_import(std::move(request), path(input.at("output").get<std::string>()));
  if (!result) return failure(result.error());
  return 0;
}
