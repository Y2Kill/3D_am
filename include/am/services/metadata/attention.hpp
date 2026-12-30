#pragma once

#include "am/services/metadata/service.hpp"

namespace am::metadata {
struct AttentionRequest {
  std::string action;
  std::vector<std::string> ids;
  std::optional<std::string> note;  // Absent preserves an existing note, empty removes it.
  std::stop_token stop{};
  std::function<void()> on_progress{};
};

Result<Json> attention(catalog::Catalog&, const AttentionRequest&);
}  // namespace am::metadata
