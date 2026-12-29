#include <gtest/gtest.h>

#include <array>

#include "am/services/export/selection.hpp"
#include "am/domain/manifest/original_paths.hpp"

namespace {
namespace ex = am::exporting;
// This policy fixture deliberately needs no ZIP: V1/V2/V3 validation belongs
// to the repository; selection reads only the retained manifest's known DOM.
constexpr std::string_view kManifest = R"({"format":{"id":"am-asset","major":1,"minor":0},
  "files":[
    {"id":"model","storage_path":"content/a/model.stl"},
    {"id":"image","storage_path":"content/a/picture.png","type":{"id":"image.png"}},
    {"id":"preview","storage_path":"generated/a/preview.bin"},
    {"id":"slicer","storage_path":"content/a/output.ctb","type":{"id":"slice.ctb"}},
    {"id":"other","storage_path":"content/a/other.bin"}],
  "historical_files":[{"id":"removed","storage_path":"content/a/old.stl"}],
  "previews":{"items":[{"id":"preview-id","file_id":"preview"}]}})";

TEST(OriginalPaths, NestedEntriesReplacementsAndFallbacks) {
  RecordProperty("req", "ADR-0012|ADR-0035");
  auto document = am::manifest::parse_manifest(kManifest);
  ASSERT_TRUE(document);
  auto& doc = document->known();
  doc["inputs"] = nlohmann::ordered_json::parse(R"([{
    "objects":[{"id":"top","kind":"archive"},
               {"id":"inner","parent_object_id":"top","parent_entry_id":"p"},
               {"id":"child","parent_object_id":"inner","parent_entry_id":"q"}],
    "entries":[{"id":"skip","object_id":"top","path":"ignored","result":"excluded"},
               {"id":"f","object_id":"child","file_id":"model","path":"a/деталь.stl",
                "path_raw":{"base64":"eA=="},"result":"included_renamed"},
               {"id":"p","object_id":"top","path":"sub/inner.tar.zip","result":"excluded"},
               {"id":"q","object_id":"inner","path":"pack.7z","result":"excluded"},
               {"id":"g","object_id":"top","file_id":"model","path":"alias.stl","result":"included"}]
  }])");
  doc["files"][0]["origin_kind"] = "user_added";
  auto names = am::manifest::original_paths(*document);
  ASSERT_TRUE(names) << am::to_log_string(names.error());
  const auto& model = names->at("model");
  EXPECT_EQ(model.path, "sub/inner.tar/pack/a/деталь.stl");
  EXPECT_EQ(model.name(), "деталь.stl");
  EXPECT_EQ(model.components(), (std::vector<std::string_view>{"sub","inner.tar","pack","a","деталь.stl"}));
  EXPECT_EQ(model.alternatives, (std::vector<std::string>{"alias.stl"}));
  EXPECT_EQ(names->at("preview").path, "generated/a/preview.bin");
  EXPECT_EQ(names->at("other").path, "other.bin");
}

TEST(OriginalPaths, SeveralRootsKeepTheirFolders) {
  RecordProperty("req", "ADR-0012|ADR-0035");
  using J = nlohmann::ordered_json;
  // Object, source path, stored path, original path.
  struct Row {
    const char *object, *path, *stored, *expected;
  };
  const auto check = [](J objects, const std::vector<Row>& rows) {
    auto document = am::manifest::parse_manifest(kManifest);
    ASSERT_TRUE(document);
    auto& doc = document->known();
    J files = J::array(), entries = J::array();
    for (std::size_t i = 0; i < rows.size(); ++i) {
      const auto id = "f" + std::to_string(i);
      files.push_back({{"id", id}, {"storage_path", std::string("content/input/") + rows[i].stored}});
      entries.push_back({{"id", "e" + std::to_string(i)}, {"object_id", rows[i].object}, {"file_id", id},
                         {"path", rows[i].path}, {"result", "included"}});
    }
    doc["files"] = files;
    doc["inputs"] = J::array({J{{"objects", std::move(objects)}, {"entries", entries}}});
    auto names = am::manifest::original_paths(*document);
    ASSERT_TRUE(names) << am::to_log_string(names.error());
    for (std::size_t i = 0; i < rows.size(); ++i)
      EXPECT_EQ(names->at("f" + std::to_string(i)).path, rows[i].expected) << rows[i].stored;
  };
  const J a{{"id", "a"}, {"kind", "directory"}, {"name", "A"}}, b{{"id", "b"}, {"kind", "directory"}, {"name", "B"}};
  const J file{{"id", "file"}, {"kind", "file"}, {"name", "lone.stl"}};
  const auto archive = [](const char* id, const char* path) {
    return J{{"id", id}, {"kind", "archive"}, {"name", path}, {"relative_path", path}};
  };
  check(J::array({a, b, file, archive("deep", "in/deep.zip"), archive("pack", "pack.zip")}),
        {{"a", "model.stl", "A/model.stl", "A/model.stl"},
         {"b", "long name.stl", "B/lon~0123abcd.stl", "B/long name.stl"},
         {"file", "lone.stl", "lone.stl", "lone.stl"},
         {"deep", "model.stl", "B/in/deep/model.stl", "B/in/deep/model.stl"},
         {"pack", "model.stl", "pack/model.stl", "pack/model.stl"}});
  // One folder: import adds no name, even when a subfolder repeats it.
  check(J::array({a, archive("pack", "pack.zip")}),
        {{"a", "A/x.stl", "A/x.stl", "A/x.stl"}, {"pack", "y.stl", "pack/y.stl", "pack/y.stl"}});
  // The same objects, but the archive was a separate root beside the folder.
  check(J::array({a, archive("pack", "pack.zip")}),
        {{"a", "A/x.stl", "A/A/x.stl", "A/A/x.stl"}, {"pack", "y.stl", "pack/y.stl", "pack/y.stl"}});
  // Equal folder names: storage adds a tag, the source name stays.
  auto twin = b;
  twin["name"] = "A";
  check(J::array({a, twin}), {{"a", "x.stl", "A/x.stl", "A/x.stl"}, {"b", "x.stl", "A~0123abcd/x.stl", "A/x.stl"}});
}

TEST(ExportSelection, CurrentFilesAndPreviewsFollowUnionInManifestOrder) {
  RecordProperty("req", "K-10|K-46");
  auto document = am::manifest::parse_manifest(kManifest);
  ASSERT_TRUE(document) << am::to_log_string(document.error());
  const std::array preview{ex::Preset::model_preview};
  const std::array ids{std::string("other"), std::string("model"), std::string("other")};
  auto result = ex::select_files(*document, preview, ids);
  ASSERT_TRUE(result) << am::to_log_string(result.error());
  EXPECT_EQ(*result, (std::vector<std::size_t>{0, 1, 2, 4}));
  const std::array slicer{ex::Preset::slicer};
  result = ex::select_files(*document, slicer, {});
  ASSERT_TRUE(result);
  EXPECT_EQ(*result, (std::vector<std::size_t>{0, 3}));
  const std::array all{ex::Preset::all};
  result = ex::select_files(*document, all, {});
  ASSERT_TRUE(result);
  EXPECT_EQ(*result, (std::vector<std::size_t>{0, 1, 2, 3, 4}));
}

TEST(ExportSelection, UnknownAndHistoricalIdsFailEvenAlongsideAllPreset) {
  RecordProperty("req", "K-10|K-46");
  auto document = am::manifest::parse_manifest(kManifest);
  ASSERT_TRUE(document);
  const std::array all{ex::Preset::all};
  for (const std::string id : {"unknown", "removed"}) {
    const std::array requested{id};
    auto result = ex::select_files(*document, all, requested);
    ASSERT_FALSE(result);
    EXPECT_EQ(result.error().message_id, "am.export.file_unknown");
    EXPECT_EQ(result.error().ctx.detail, id);
  }
  auto empty = ex::select_files(*document, {}, {});
  ASSERT_FALSE(empty);
  EXPECT_EQ(empty.error().message_id, "am.export.selection_empty");
  auto no_files = am::manifest::parse_manifest(R"({"files":[]})");
  ASSERT_TRUE(no_files);
  empty = ex::select_files(*no_files, all, {});
  ASSERT_FALSE(empty);
  EXPECT_EQ(empty.error().message_id, "am.export.selection_empty");
}
}  // namespace
