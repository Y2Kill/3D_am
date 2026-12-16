#pragma once
#include <map>
#include "am/foundation/paths.hpp"
#include "am/foundation/unicode.hpp"
#include "detail.hpp"

namespace am::import::detail {
inline std::string storage_name(std::string_view original) {
  auto value=take(unicode::nfc(original));
  // ZipPathMapper's historical byte policy predates the strict DEL/C1 ban.
  for(std::size_t i=0;i<value.size();++i) {
    if(value[i]=='\x7f') value[i]='_';
    else if(static_cast<unsigned char>(value[i])==0xc2 && i+1<value.size() &&
        static_cast<unsigned char>(value[i+1])>=0x80 && static_cast<unsigned char>(value[i+1])<=0x9f)
      value.replace(i,2,"_");
  }
  return value;
}

// Keys retain source spelling. The same assignment is used for the directory
// record and every child, including children listed before their parent.
class Placement {
 public:
  explicit Placement(paths::ZipPathMapper& mapper, std::string prefix={})
      : mapper_(mapper), prefix_(std::move(prefix)) {}

  std::string destination(std::string_view path) {
    const auto slash=path.find_last_of("/\\");
    if (slash==path.npos) return prefix_+std::string(path);
    const auto parent=directory(path.substr(0,slash));
    return parent.zip_path+"/"+std::string(path.substr(slash+1));
  }
  paths::MappedPath directory(std::string_view path) {
    // Store a component once under its parent. Keeping a copy of every
    // full source prefix would be quadratic in the depth of a single name.
    std::size_t parent=0;
    const Directory* last=nullptr;
    for(auto start=path.find_first_not_of("/\\");start!=path.npos;) {
      const auto end=path.find_first_of("/\\",start);
      const auto part=path.substr(start,end-start);
      auto [it,inserted]=dirs_.try_emplace(std::pair{parent,std::string(part)});
      if(inserted) {
        it->second.id=dirs_.size();
        it->second.mapped=assign(last?last->mapped.zip_path+"/":prefix_,part);
      }
      last=&it->second;
      parent=last->id;
      if(end==path.npos) break;
      start=path.find_first_not_of("/\\",end);
    }
    if(last) return last->mapped;
    return {prefix_.empty()?std::string{}:prefix_.substr(0,prefix_.size()-1),paths::RenameReason::invalid_chars};
  }
  paths::MappedPath file(std::string_view path) {
    const auto name=destination(path);
    return assign({},name);
  }
 private:
  paths::MappedPath assign(const std::string& prefix,std::string_view part) {
    auto normalized=storage_name(part);
    auto result=mapper_.map(prefix+normalized);
    result.zip_path.erase(0,mapper_.root().size());
    if(result.reason==paths::RenameReason::none && normalized!=take(unicode::nfc(part)))
      result.reason=paths::RenameReason::invalid_chars;
    return result;
  }
  paths::ZipPathMapper& mapper_;
  std::string prefix_;
  struct Directory { std::size_t id=0; paths::MappedPath mapped; };
  std::map<std::pair<std::size_t,std::string>,Directory> dirs_;
};
} // namespace am::import::detail
