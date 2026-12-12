#pragma once
#include <array>

#include "am/services/match/match.hpp"
#include "am/storage/library/library.hpp"

namespace am::match {
struct RelationsOptions {
  std::string action, kind, asset, state;
  std::optional<std::string> note;
  std::vector<std::array<std::string, 2>> pairs;
  std::vector<std::string> assets, filters;
  std::optional<std::filesystem::path> source;
  bool confirmed = false, replace_conflicts = false;
  // Request-local fault injection, after each write and before COMMIT.
  std::function<Result<void>(std::size_t)> after_pair;
};
struct ReviewOptions {
  std::string action, name, id;
  Options matching;
  std::optional<std::array<std::string, 2>> cursor;
};
struct RelationsOutcome {
  Json summary = Json::object();
  std::vector<Error> warnings;
};
class Relations {
 public:
  explicit Relations(library::Library& library) : library_(library) {}
  Result<RelationsOutcome> run(const RelationsOptions&, const Sink&);
  Result<RelationsOutcome> review(const ReviewOptions&, const Sink&);
  Result<Json> get_review(std::string_view name, std::string_view id);
  Result<bool> resume(Options&, std::string_view name, std::string_view id);
  Result<std::optional<Json>> verdict(const Endpoint&, const Endpoint&);

 private:
  library::Library& library_;
};
}  // namespace am::match
