#include "result.hpp"

#include <map>

#include "am/foundation/tag_key.hpp"

namespace am::metadata {
void tag_warnings(Json& result, const Json& tags) {
  std::map<std::string, std::string> seen;
  for (const auto& item : tags) {
    const auto& tag = item.get_ref<const std::string&>();
    auto key = unicode::tag_search_key(tag);
    if (!key) throw key.error();
    auto [it, inserted] = seen.try_emplace(std::move(*key), tag);
    if (!inserted && it->second != tag) warn(result, "metadata.tag_variant", {{"tag", tag}, {"other", it->second}});
  }
}
}  // namespace am::metadata
