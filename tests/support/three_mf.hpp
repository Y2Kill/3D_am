#pragma once

#include <string>
#include <utility>
#include <vector>
#ifdef AM_WITH_RENDER3D
#include <stdexcept>
#include "am/storage/asset_zip/writer.hpp"
#endif

namespace three_mf_test {
using std::string;
using Parts = std::vector<std::pair<string,string>>;
inline const string root = "3d/3dmodel.model";
inline const string ns = R"( xmlns:p="http://schemas.microsoft.com/3dmanufacturing/production/2015/06")";
inline const string required = ns + R"( requiredextensions="p")";
inline const string triangle =
    R"(<mesh><vertices><vertex x="0" y="0" z="0"/><vertex x="1" y="0" z="0"/><vertex x="0" y="2" z="0"/>)"
    R"(</vertices><triangles><triangle v1="0" v2="1" v3="2"/></triangles></mesh>)";

inline string object(int id, const string& body = triangle, string type = "model") {
  return "<object id=\"" + std::to_string(id) + "\" type=\"" + type + "\">" + body + "</object>";
}
inline string item(int id, const string& attributes = {}) {
  return "<item objectid=\"" + std::to_string(id) + "\"" + attributes + "/>";
}
inline string model(const string& resources = object(1), const string& items = item(1), const string& attrs = {}) {
  return R"(<model xmlns="http://schemas.microsoft.com/3dmanufacturing/core/2015/02" xml:lang="en-US")" +
      attrs + "><resources>" + resources + "</resources><build>" + items + "</build></model>";
}
inline string rels(const string& target) {
  return R"(<Relationships xmlns="http://schemas.openxmlformats.org/package/2006/relationships">)"
      R"(<Relationship Type="http://schemas.microsoft.com/3dmanufacturing/2013/01/3dmodel" Id="a" Target=")" +
      target + "\"/></Relationships>";
}
#ifdef AM_WITH_RENDER3D
inline string package(Parts parts) {
  using namespace am::asset_zip;
  parts.emplace_back("[Content_Types].xml",
      R"(<Types xmlns="http://schemas.openxmlformats.org/package/2006/content-types">)"
      R"(<Default Extension="model" ContentType="application/vnd.ms-package.3dmanufacturing-3dmodel+xml"/>)"
      R"(<Default Extension="rels" ContentType="application/vnd.openxmlformats-package.relationships+xml"/></Types>)");
  auto sink = std::make_shared<MemorySink>();
  WriterOptions options;
  options.path_profile = am::paths::ContainerPathProfile::plain;
  auto zip = ZipWriter::create(sink,options);
  if (!zip) throw std::runtime_error("Cannot create test 3MF");
  for (auto& [path,data] : parts) {
    EntryOptions entry;
    entry.uncompressed_size = data.size();
    auto out = zip->begin_entry(path,entry);
    if (!out || !out->write(std::as_bytes(std::span(data))) || !out->finish())
      throw std::runtime_error("Cannot write test 3MF part " + path);
  }
  if (!zip->finish()) throw std::runtime_error("Cannot finish test 3MF");
  return {reinterpret_cast<const char*>(sink->bytes().data()),sink->bytes().size()};
}
inline string project(const string& xml) {
  return package({{"_rels/.rels",rels("/3D/3dmodel.model")},{"3D/3dmodel.model",xml}});
}
#endif
}  // namespace three_mf_test
