#include <gtest/gtest.h>

#include "../support/scratch.hpp"
#include "am/application/lookup_service.hpp"
#include "am/foundation/uuid.hpp"
#include "lookup_fixture.hpp"

namespace {
using namespace lookup_test;
class Lookup : public testing::Test {
 protected:
  std::unique_ptr<Fixture> world;
  am::match::LookupRequest request;
  std::string asset;
  fs::path original;
  void SetUp() override {
    RecordProperty("req", "K-70|K-84|K-109|SC-15");
    world =
        std::make_unique<Fixture>(fs::path(test_scratch::directory(AM_LIBRARY_TEST_ROOT)) / am::Uuid::v4().to_string());
    original = zip(world->source / "original.zip", {{"a.stl", "alpha1234"}, {"b.bin", "beta5678"}});
    asset = world->import(original).at("asset_id").get<std::string>();
    request.scan.profile = take(am::application::load_import_profile());
    request.work = world->workspace;
  }
  std::vector<J> run(const std::vector<fs::path>& paths, std::string mode = "fast") {
    request.scan.roots = paths;
    request.mode = std::move(mode);
    std::vector<J> rows;
    take(am::application::lookup_library(world->library, request, [&](const auto& row) -> am::Result<void> {
      rows.push_back(row);
      return {};
    }));
    EXPECT_TRUE(fs::is_empty(world->workspace));
    return rows;
  }
  static const J& summary(const std::vector<J>& rows) {
    for (const auto& row : rows)
      if (row["type"] == "object_summary") return row;
    throw std::runtime_error("No object summary");
  }
  const J* evidence(const std::vector<J>& rows, const std::string& method) {
    for (const auto& row : rows)
      if (row["type"] == "match" && row["asset"]["asset"] == asset)
        for (const auto& e : row["evidence"])
          if (e["method"] == method) return &e;
    return nullptr;
  }
};
TEST_F(Lookup, SameInputRepackDeepAndWeakCrcAreDistinctAndDeterministic) {
  const auto before = sha(original);
  const auto exact = run({original});
  ASSERT_NE(evidence(exact, "sha256_input"), nullptr);
  EXPECT_EQ(summary(exact)["result"], "found_exact");
  const auto repacked =
      zip(world->source / "repacked.zip", {{"different/a.stl", "alpha1234", 8}, {"else/b.bin", "beta5678", 8}});
  const auto fast = run({repacked});
  EXPECT_EQ(summary(fast)["result"], "found_heuristic_only");
  EXPECT_EQ(evidence(fast, "crc32_size"), nullptr);
  request.matching.include_weak = true;
  const auto weak = run({repacked});
  auto crc = evidence(weak, "crc32_size");
  ASSERT_NE(crc, nullptr);
  EXPECT_FALSE((*crc)["exact"].get<bool>());
  EXPECT_EQ((*crc)["details"]["matched"], 2);
  EXPECT_EQ((*crc)["details"]["total"], 2);
  const auto deep = run({repacked}, "deep");
  ASSERT_NE(evidence(deep, "set_equal"), nullptr);
  EXPECT_EQ(summary(deep)["result"], "found_exact");
  EXPECT_EQ(J(deep).dump(), J(run({repacked}, "deep")).dump());
  EXPECT_EQ(sha(original), before);
}
TEST_F(Lookup, PartialSetAndFilesUseActualBytesRatherThanNames) {
  const auto half = zip(world->source / "half.zip", {{"renamed.stl", "alpha1234"}});
  const auto rows = run({half}, "deep");
  const auto overlap = evidence(rows, "set_overlap");
  ASSERT_NE(overlap, nullptr);
  EXPECT_DOUBLE_EQ((*overlap)["score"].get<double>(), 0.5);
  EXPECT_EQ((*overlap)["details"]["intersection"], 1);
  EXPECT_EQ((*overlap)["details"]["union"], 2);
  write(world->source / "file.stl", "alpha1234");
  EXPECT_NE(evidence(run({world->source / "file.stl"}), "sha256_file"), nullptr);
  write(world->source / "a.stl", "other9876");
  const auto wrong = run({world->source / "a.stl"}, "deep");
  EXPECT_EQ(summary(wrong)["result"], "found_heuristic_only");
  EXPECT_EQ(evidence(wrong, "sha256_file"), nullptr);
}
TEST_F(Lookup, RepeatedShaKeepsOrderedExamplesAndAllImportReferences) {
  std::vector<Entry> copies;
  for (int i = 0; i < 5; ++i) copies.emplace_back(std::to_string(i) + ".bin", "copies");
  asset = world->import(zip(world->source / "duplicates.zip", copies)).at("asset_id").get<std::string>();
  write(world->source / "copy.bin", "copies");
  const auto hash = sha(world->source / "copy.bin");
  am::match::LookupObject object;
  for (int i = 0; i < 7; ++i) {
    auto& file = object.files.emplace_back();
    file.id = "e" + std::to_string(i);
    file.size = "6";
    file.sha256 = hash;
    file.name_usable = false;
  }
  am::match::Service service(world->catalog->library().database(am::library::DatabaseKind::index));
  std::vector<J> rows, refs;
  auto sink = [&](const J& row) -> am::Result<void> {
    rows.push_back(row);
    return {};
  };
  take(service.find_for_object(object, {}, false, sink));
  take(service.find_for_object(object, {}, false, sink, [&](std::string_view owner, const J& ref) -> am::Result<void> {
    EXPECT_EQ(owner, asset);
    EXPECT_EQ(ref.at("method"), "sha256_file");
    refs.push_back(ref);
    return {};
  }));
  ASSERT_EQ(rows.size(), 2u);
  EXPECT_EQ(rows[0].dump(), rows[1].dump());
  const auto* match = evidence(rows, "sha256_file");
  ASSERT_NE(match, nullptr);
  const auto& details = match->at("details");
  EXPECT_EQ(details.at("file_pairs"), 35);
  EXPECT_EQ(details.at("shared_files"), 1);
  EXPECT_EQ(details.at("shared_bytes"), "6");
  const auto& examples = details.at("files");
  ASSERT_EQ(examples.size(), 20u);
  ASSERT_EQ(refs.size(), 35u);
  for (std::size_t i = 0; i < refs.size(); ++i) {
    EXPECT_EQ(refs[i].at("node"), object.files[i % 7].id);
    if (i % 7) {
      EXPECT_EQ(refs[i].at("object_id"), refs[i - 1].at("object_id"));
    } else if (i) {
      EXPECT_LT(refs[i - 1].at("object_id"), refs[i].at("object_id"));
    }
    if (i < examples.size()) {
      EXPECT_EQ(examples[i].at("source_ref"), refs[i].at("node"));
      EXPECT_EQ(examples[i].at("file_ref"), refs[i].at("object_id"));
    }
  }
}
TEST_F(Lookup, MultipleInputsKeepArgumentOrderAndUnknownFilesAreNotFound) {
  const auto unknown = world->source / "unrelated.xyz";
  write(unknown, "This file does not occur in the imported fixture.");
  const auto rows = run({unknown, original});
  std::vector<std::string> kinds, ids, results;
  for (const auto& row : rows) {
    kinds.push_back(row.at("type").get<std::string>());
    if (row["type"] == "object") ids.push_back(row["id"]);
    if (row["type"] == "object_summary") results.push_back(row["result"]);
  }
  EXPECT_EQ(ids, (std::vector<std::string>{"o1", "o2"}));
  EXPECT_EQ(results, (std::vector<std::string>{"not_found", "found_exact"}));
  EXPECT_EQ(kinds,
            (std::vector<std::string>{"object", "object_summary", "object", "match", "object_summary", "summary"}));
  EXPECT_EQ(rows.front()["paths"][0]["path"], am::import::describe_source_path(unknown)["path"]);
  EXPECT_EQ(rows.back()["objects"], 2);
}
// A5-003: the declared set is larger than the verified subset.
TEST_F(Lookup, AuditReadyDeliveryChecksEveryDeclaredFile) {
  auto db = am::db::Connection::borrow(world->catalog->library().database(am::library::DatabaseKind::index));
  auto q = take(db.prepare("SELECT manifest_json FROM assets"));
  ASSERT_EQ(take(q.step()), am::db::Step::row);
  const auto text = take(q.text(0));
  const auto manifest = J::parse(text);
  std::vector<Entry> entries{{"manifest.json", text}};
  for (const auto& f : manifest.at("files")) {
    const auto path = f.at("storage_path").get<std::string>();
    entries.emplace_back(path, path.ends_with("a.stl") ? "alpha1234" : "beta5678");
  }
  ASSERT_EQ(entries.size(), 3u);
  const auto path = world->source / "delivery/partial.zip";
  const auto check = [&](std::string mode, std::string reason) {
    const auto rows = run({path}, mode);
    EXPECT_EQ(summary(rows)["completeness"], "incomplete");
    const auto& reasons = summary(rows)["reasons"];
    EXPECT_NE(std::find(reasons.begin(), reasons.end(), reason), reasons.end());
    EXPECT_EQ(evidence(rows, "set_equal"), nullptr);
    EXPECT_EQ(evidence(rows, "set_overlap"), nullptr);
    if (mode == "deep") EXPECT_NE(evidence(rows, "sha256_file"), nullptr);
  };
  zip(path, entries);
  ASSERT_NE(evidence(run({path}, "deep"), "set_equal"), nullptr);
  entries.back().data[0] = 'X';
  zip(path, entries);
  auto fast = run({path});
  EXPECT_EQ(summary(fast)["completeness"], "complete");
  check("deep", "asset_file_hash_mismatch");
  entries.back().data.push_back('!');
  zip(path, entries);
  check("fast", "asset_file_size_mismatch");
  entries.pop_back();
  zip(path, entries);
  check("fast", "asset_file_missing");
  check("deep", "asset_file_missing");
  const auto directory = run({path.parent_path()}, "deep");
  EXPECT_EQ(summary(directory)["completeness"], "incomplete");
  EXPECT_EQ(evidence(directory, "set_overlap"), nullptr);
}

// A5-006: the suffix alone does not prove a volume set.
TEST_F(Lookup, AuditVolumeHintsRemainIndependent) {
  const auto a = world->source / "sample.part1.rar", b = world->source / "sample.part2.rar";
  write(a, "alpha1234");
  write(b, "beta5678");
  const auto rows = run({a, b}, "deep");
  EXPECT_EQ(rows.back()["objects"], 2);
  for (const auto& row : rows) {
    if (row["type"] == "object") EXPECT_EQ(row["kind"], "file");
    if (row["type"] == "object_summary") EXPECT_EQ(row["completeness"], "complete");
  }
  EXPECT_NE(evidence(rows, "sha256_file"), nullptr);
}

// A5-007: a complete directory and a truncated one can have the same observed nodes.
TEST_F(Lookup, AuditWalkLimitBelongsToUnfinishedRoots) {
  const auto dir = world->source / "root", next = world->source / "next";
  write(dir / "a", "alpha1234");
  write(dir / "b", "beta5678");
  write(next, "later");
  request.scan.profile.settings["limits"]["max_entries"] = 3;
  auto rows = run({dir, next}, "deep");
  EXPECT_EQ(summary(rows)["completeness"], "complete");
  EXPECT_NE(evidence(rows, "set_equal"), nullptr);
  EXPECT_EQ(rows.back()["completeness"]["incomplete_objects"], 1);
  write(dir / "c", "more");
  rows = run({dir, next}, "deep");
  EXPECT_EQ(rows.back()["completeness"]["incomplete_objects"], 2);
  EXPECT_EQ(evidence(rows, "set_equal"), nullptr);
}
TEST_F(Lookup, WalkLimitPreservesTheKindOfAnUnvisitedDirectory) {
  const auto file = world->source / "first.bin", directory = world->source / "limited-directory";
  write(file, "first input");
  write(directory / "later.bin", "later input");
  request.scan.profile.settings["limits"]["max_entries"] = 1;
  const auto rows = run({file, directory}, "deep");
  std::vector<J> inputs, summaries;
  for (const auto& row : rows) {
    if (row["type"] == "object") inputs.push_back(row);
    if (row["type"] == "object_summary") summaries.push_back(row);
  }
  ASSERT_EQ(inputs.size(), 2u);
  ASSERT_EQ(summaries.size(), 2u);
  EXPECT_EQ(inputs[1]["kind"], "directory");
  EXPECT_EQ(summaries[1]["completeness"], "incomplete");
  EXPECT_NE(std::find(summaries[1]["reasons"].begin(), summaries[1]["reasons"].end(), J("max_entries")),
            summaries[1]["reasons"].end());
}
TEST_F(Lookup, DirectoryIsOneSetAndNestedArchivesDoNotCountTheirPackagingTwice) {
  write(world->source / "directory/one/a.stl", "alpha1234");
  write(world->source / "directory/two/b.bin", "beta5678");
  request.scan.profile = take(am::application::load_import_profile("telegram"));
  auto rows = run({world->source / "directory"}, "deep");
  EXPECT_EQ(rows.back()["objects"], 1);
  ASSERT_NE(evidence(rows, "set_equal"), nullptr);
  const auto inner = build({{"a.stl", "alpha1234"}, {"b.bin", "beta5678"}});
  zip_test::Entry nested;
  nested.name = "inside.zip";
  nested.method = 8;
  nested.data.assign(reinterpret_cast<const char*>(inner.bytes.data()), inner.bytes.size());
  const auto outer = zip(world->source / "nested.zip", {nested});
  unsigned temporary = 0;
  request.scan.hooks.on_archive_temporary = [&](auto n) { temporary += n > 0; };
  rows = run({outer});
  EXPECT_EQ(temporary, 0u);
  EXPECT_EQ(evidence(rows, "set_equal"), nullptr);
  rows = run({outer}, "deep");
  ASSERT_NE(evidence(rows, "set_equal"), nullptr);
  EXPECT_GT(temporary, 0u);
  EXPECT_EQ((*evidence(rows, "set_equal"))["details"]["union"], 2);
}
TEST_F(Lookup, CertainExclusionsProbableNamesAndIncompleteSetsStayExplicit) {
  zip_test::Entry excluded;
  excluded.name = "__MACOSX/._part";
  excluded.data = std::string("\0\5\26\7", 4) + std::string(24, '\0');
  const auto with_noise = zip(world->source / "noise.zip",
                              {{"a.stl", "alpha1234"}, {"b.bin", "beta5678"}, excluded, {".DS_Store", "custom"}});
  auto rows = run({with_noise}, "deep");
  EXPECT_EQ(summary(rows)["excluded_entries"], 1);
  EXPECT_EQ(summary(rows)["probable_exclusions"], 1);
  EXPECT_NE(evidence(rows, "set_overlap"), nullptr);
  request.scan.profile.settings["limits"]["max_unpacked_bytes"] = 4;
  rows = run({with_noise}, "deep");
  EXPECT_EQ(summary(rows)["completeness"], "incomplete");
  EXPECT_EQ(evidence(rows, "set_equal"), nullptr);
  EXPECT_EQ(evidence(rows, "set_overlap"), nullptr);
  request.scan.profile = take(am::application::load_import_profile());
  request.max_object_hash_bytes = 1;
  rows = run({original});
  EXPECT_EQ(summary(rows)["hash_skipped"], "size");
  EXPECT_EQ(summary(rows)["completeness"], "incomplete");
  EXPECT_EQ(evidence(rows, "sha256_input"), nullptr);
}
TEST_F(Lookup, ReadyAssetRevisionRelationsUseManifestIdentityAndOnlyUsefulFiles) {
  const auto original_asset = world->asset_path(asset);
  const auto first = world->source / "ready-first.zip";
  fs::copy_file(original_asset, first);
  auto rows = run({first}, "deep");
  ASSERT_NE(evidence(rows, "same_asset_id"), nullptr);
  EXPECT_EQ((*evidence(rows, "same_asset_id"))["kind"], "same_revision_same_content");
  ASSERT_NE(evidence(rows, "set_equal"), nullptr);
  EXPECT_EQ((*evidence(rows, "set_equal"))["details"]["union"], 2);
  am::repository::SetMetadata metadata;
  metadata.field = "title";
  metadata.value = "Changed";
  am::repository::ChangeRequest change;
  change.ref = {world->catalog->library().config().library_id, asset};
  change.expected_rev = 1;
  change.ops = {metadata};
  take(world->catalog->library().assets().change(change));
  rows = run({first});
  ASSERT_NE(evidence(rows, "same_asset_id"), nullptr);
  EXPECT_EQ((*evidence(rows, "same_asset_id"))["kind"], "older");
  const auto newer = world->source / "ready-newer.zip";
  fs::copy_file(original_asset, newer);
  auto db = am::db::Connection::borrow(world->catalog->library().database(am::library::DatabaseKind::index));
  take(db.exec("UPDATE assets SET revision=1,manifest_sha256='different'"));
  rows = run({newer});
  EXPECT_EQ((*evidence(rows, "same_asset_id"))["kind"], "newer");
  rows = run({first});
  EXPECT_EQ((*evidence(rows, "same_asset_id"))["kind"], "same_revision_different_content");
}
TEST_F(Lookup, CancellationErrorsAndReadOnlyBoundariesLeaveNoWorkspaceOrWrites) {
  request.scan.roots = {world->library};
  auto denied =
      am::application::lookup_library(world->library, request, [](const auto&) -> am::Result<void> { return {}; });
  ASSERT_FALSE(denied);
  EXPECT_EQ(denied.error().message_id, "am.lookup.input_inside_library");
  request.scan.roots = {original};
  request.work = world->library / "bad";
  denied = am::application::lookup_library(world->library, request, [](const auto&) -> am::Result<void> { return {}; });
  ASSERT_FALSE(denied);
  EXPECT_EQ(denied.error().message_id, "am.lookup.work_overlap");
  EXPECT_FALSE(fs::exists(world->library / "bad"));
  request.work = world->workspace;
  std::stop_source stop;
  request.matching.stop = stop.get_token();
  request.scan.hooks.on_archive_read = [&](auto, auto) { stop.request_stop(); };
  const auto bytes = sha(original);
  denied = am::application::lookup_library(world->library, request, [](const auto&) -> am::Result<void> { return {}; });
  ASSERT_FALSE(denied);
  EXPECT_EQ(denied.error().code, am::Errc::cancelled);
  EXPECT_TRUE(fs::is_empty(world->workspace));
  EXPECT_EQ(sha(original), bytes);
}
TEST_F(Lookup, AmbiguousLegacyNamesDoNotDisableCrcOrDeepHashes) {
  zip_test::Entry legacy;
  legacy.name = "\xe9.stl";
  legacy.flags = 0;
  legacy.data = "alpha1234";
  const auto file = zip(world->source / "legacy.zip", {legacy});
  request.matching.include_weak = true;
  auto rows = run({file});
  EXPECT_EQ(summary(rows)["ambiguous_names"], 1);
  EXPECT_EQ(evidence(rows, "name_size"), nullptr);
  ASSERT_NE(evidence(rows, "crc32_size"), nullptr);
  EXPECT_EQ(summary(rows)["result"], "found_heuristic_only");
  rows = run({file}, "deep");
  EXPECT_NE(evidence(rows, "sha256_file"), nullptr);
  EXPECT_EQ(summary(rows)["completeness"], "complete");
}
TEST_F(Lookup, Verified3mfRemainsAnAtomicFileInsideAndOutsideAnArchive) {
  const auto project = zip(world->source / "project.3mf", {{"3D/3dmodel.model", "synthetic model"}});
  asset = world->import(project).at("asset_id").get<std::string>();
  auto rows = run({project}, "deep");
  ASSERT_NE(evidence(rows, "set_equal"), nullptr);
  EXPECT_EQ((*evidence(rows, "set_equal"))["details"]["union"], 1);
  std::ifstream input(project, std::ios::binary);
  zip_test::Entry e;
  e.name = "project.3mf";
  e.method = 8;
  e.data.assign(std::istreambuf_iterator<char>(input), {});
  rows = run({zip(world->source / "project-wrapper.zip", {e})}, "deep");
  ASSERT_NE(evidence(rows, "set_equal"), nullptr);
  EXPECT_EQ((*evidence(rows, "set_equal"))["details"]["union"], 1);
}
TEST_F(Lookup, FanoutAndHistoricalCrcResultsAreFilteredWithoutChangingDedup) {
  auto other = zip(world->source / "other.zip", {{"different.stl", "alpha1234"}});
  world->import(other);
  write(world->source / "external.txt", "alpha1234");
  request.matching.max_file_fanout = 1;
  auto rows = run({world->source / "external.txt"});
  EXPECT_EQ(summary(rows)["fanout_skipped"]["sha256_file"], 1);
  EXPECT_EQ(summary(rows)["result"], "not_found");
  request.matching.max_file_fanout = 50;
  request.matching.include_weak = true;
  const auto repacked = zip(world->source / "crc.zip", {{"x.dat", "alpha1234"}, {"y.dat", "beta5678"}});
  auto db = am::db::Connection::borrow(world->catalog->library().database(am::library::DatabaseKind::index));
  auto q = take(db.prepare("UPDATE input_entries SET result='excluded' WHERE asset_id=? AND size='9'"));
  take(q.bind(1, asset));
  take(q.step());
  rows = run({repacked});
  const auto crc = evidence(rows, "crc32_size");
  ASSERT_NE(crc, nullptr);
  EXPECT_EQ((*crc)["details"]["matched"], 1);
  EXPECT_EQ((*crc)["details"]["total"], 2);
  EXPECT_DOUBLE_EQ((*crc)["score"].get<double>(), 0.5);
}
#ifdef AM_ARCHIVE_FIXTURES
std::vector<fs::path> archive_case(const fs::path& dest, const std::string& name) {
  std::ifstream file(fs::path(AM_ARCHIVE_FIXTURES) / "cases.json");
  const auto cases = J::parse(file);
  for (const auto& c : cases.at("cases"))
    if (c.at("name") == name) {
      fs::create_directories(dest);
      std::vector<fs::path> paths;
      for (const auto& source : c.at("volumes")) {
        const auto original =
            fs::path(AM_ARCHIVE_FIXTURES) / fs::path(std::u8string(source.get_ref<const std::string&>().begin(),
                                                                   source.get_ref<const std::string&>().end()));
        const auto target = dest / original.filename();
        fs::copy_file(original, target);
        paths.push_back(target);
      }
      return paths;
    }
  throw std::runtime_error("Archive case missing");
}
TEST_F(Lookup, HostEntriesStreamWithoutTemporaryFilesAndMissingHostIsIncomplete) {
  const auto paths = archive_case(world->source / "rar", "rar5");
  asset = world->import(paths.front()).at("asset_id").get<std::string>();
  unsigned temporaries = 0;
  request.scan.hooks.on_archive_temporary = [&](auto n) { temporaries += n > 0; };
  auto rows = run(paths, "deep");
  ASSERT_NE(evidence(rows, "set_equal"), nullptr);
  EXPECT_NE(evidence(rows, "sha256_file"), nullptr);
  EXPECT_EQ(temporaries, 0u);
  EXPECT_EQ(summary(rows)["result"], "found_exact");
  const auto repacked = archive_case(world->source / "sevenzip", "7z-solid");
  rows = run(repacked, "deep");
  ASSERT_NE(evidence(rows, "set_equal"), nullptr);
  EXPECT_EQ(temporaries, 0u);
  request.scan.hooks.archive_host.executable = world->work / "missing-host.exe";
  rows = run(paths, "deep");
  EXPECT_EQ(summary(rows)["completeness"], "incomplete");
  EXPECT_EQ(evidence(rows, "set_equal"), nullptr);
  EXPECT_EQ(temporaries, 0u);
}
TEST_F(Lookup, NestedHostFailureAndCancellationRemoveAlreadyAllocatedTemporaryFiles) {
  const auto paths = archive_case(world->source / "nested-rar", "rar5");
  asset = world->import(paths.front()).at("asset_id").get<std::string>();
  std::ifstream input(paths.front(), std::ios::binary);
  zip_test::Entry e;
  e.name = "nested.rar";
  e.method = 8;
  e.data.assign(std::istreambuf_iterator<char>(input), {});
  const auto outer = zip(world->source / "outer-rar.zip", {e});
  bool allocated = false;
  request.scan.hooks.on_archive_temporary = [&](auto n) { allocated = allocated || n > 0; };
  auto rows = run({outer}, "deep");
  EXPECT_TRUE(allocated);
  ASSERT_NE(evidence(rows, "set_equal"), nullptr);
  allocated = false;
  request.scan.hooks.on_archive_read = [&](auto, auto) {
    if (allocated) throw am::Error::make(am::Errc::io_error, "Injected host read failure").id("am.archive.host_failed");
  };
  rows = run({outer}, "deep");
  EXPECT_TRUE(allocated);
  EXPECT_EQ(summary(rows)["completeness"], "incomplete");
  request.scan.hooks.on_archive_read = {};
  allocated = false;
  std::stop_source stop;
  request.matching.stop = stop.get_token();
  request.scan.hooks.on_archive_temporary = [&](auto n) {
    if (n) {
      allocated = true;
      stop.request_stop();
    }
  };
  auto cancelled =
      am::application::lookup_library(world->library, request, [](const auto&) -> am::Result<void> { return {}; });
  ASSERT_FALSE(cancelled);
  EXPECT_TRUE(allocated);
  EXPECT_EQ(cancelled.error().code, am::Errc::cancelled);
  EXPECT_TRUE(fs::is_empty(world->workspace));
}
TEST_F(Lookup, ExplicitVolumePathsAreGroupedAndMissingPartsStayIncomplete) {
  const auto parts = archive_case(world->source / "volumes", "rar5-volumes");
  asset = world->import(parts.front().parent_path()).at("asset_id").get<std::string>();
  auto rows = run(parts);
  EXPECT_EQ(rows.back()["objects"], 1);
  EXPECT_EQ(rows.front()["kind"], "volume_set");
  EXPECT_EQ(summary(rows)["result"], "found_exact");
  EXPECT_EQ(summary(rows)["completeness"], "complete");
  rows = run(parts, "deep");
  EXPECT_NE(evidence(rows, "set_equal"), nullptr);
  rows = run({parts.front()});
  EXPECT_EQ(summary(rows)["completeness"], "incomplete");
  const auto reasons = summary(rows)["reasons"].get<std::vector<std::string>>();
  EXPECT_NE(std::find(reasons.begin(), reasons.end(), "volume_missing"), reasons.end());
}
#endif
}  // namespace
