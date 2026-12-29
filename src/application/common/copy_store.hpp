#pragma once
#include "am/application/open_copy.hpp"
#include "copy_internal.hpp"

#include <map>
#include <set>

namespace am::application::copies::detail {
using Files = std::map<std::string, Identity>;
struct Tree {
  Files files;
  std::set<std::string> directories;
  bool operator==(const Tree&) const = default;
};
struct Directory;
using Pin = std::shared_ptr<Directory>;
Pin pin(const Path&, bool create = false);
Json binding(const Path&);
bool present(const Path&);
std::int64_t now();
void require_write(const Options&);
void point(const Options&, std::string_view);
bool digest(std::string_view);
Json stamp(Identity);
Identity identity(const Json&);
std::string text(const Json&, const char*);
bool matches(const Json&, std::string_view relative, std::string_view sha);

class Store {
  Pin root_pin, records_pin, files_pin;
  std::shared_ptr<void> lock;
 public:
  Path root, records, files;
  explicit Store(const Options&, bool mutate);
  std::set<std::string> ids() const;
  Path folder(const std::string&) const;
  Json read(const std::string&) const;
  std::optional<Json> find(const Path& root, const repository::AssetRef&, const std::string& file) const;
  void save(const Json&, bool first = false) const;
  Copy describe(const Json&) const;
  Tree scan(const std::string&) const;
  void collect_temps(std::stop_token) const;
  void retire_main(const Json&, std::string_view sha, std::stop_token) const;
  void remove(const Json&, std::stop_token, std::string_view single = {}, std::string_view sha = {}) const;
};
Tree expected(const Json&);
Tree stable(const Store&, const Options&, const std::string&, std::stop_token, const Tree* unchanged = nullptr);
Copy inspect(const Store&, const Json&, std::stop_token, bool reopen, const Tree*);
}  // namespace am::application::copies::detail
