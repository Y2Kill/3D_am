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
    std::string parent=prefix_;
    std::size_t start=0;
    for(auto slash=path.find('/');slash!=path.npos;slash=path.find('/',start)) {
      if(slash>start) {
        auto [it,inserted]=dirs_.try_emplace(std::string(path.substr(0,slash)));
        if(inserted) it->second=assign(parent,path.substr(start,slash-start));
        parent=it->second.zip_path+"/";
      }
      start=slash+1;
    }
    return parent+std::string(path.substr(start));
  }
  paths::MappedPath directory(const std::string& path) {
    destination(path+"/");
    return dirs_.at(path);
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
  std::map<std::string,paths::MappedPath> dirs_;
};
} // namespace am::import::detail
