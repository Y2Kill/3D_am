#include <gtest/gtest.h>
#include <algorithm>
#include <map>

#include "am/storage/archive/volume_detect.hpp"

using namespace am::archive;

namespace {
// T-057: group_volumes returns am::Result; every grouping in these tests must succeed.
GroupingResult grouped(const std::vector<std::string>& names, const VolumeNamingRules& rules = {}) {
  auto r = group_volumes(names, rules);
  EXPECT_TRUE(r.ok());
  return r ? *r : GroupingResult{};
}
}  // namespace

TEST(Volumes, RarPartWithGap) {
  auto r = grouped({"Man I Love Figures.part1.rar", "Man I Love Figures.part2.rar",
                          "Man I Love Figures.part4.rar", "preview.jpg"});
  ASSERT_EQ(r.volume_sets.size(), 1u);
  const auto& v = r.volume_sets[0];
  EXPECT_EQ(v.scheme, VolumeScheme::rar_part);
  EXPECT_EQ(v.members.size(), 3u);
  ASSERT_EQ(v.missing_indices.size(), 1u);
  EXPECT_EQ(v.missing_indices[0], 3);
  EXPECT_EQ(r.singles, std::vector<std::string>{"preview.jpg"});
}

// Real case from the inventory: volumes renamed by a download client (Telegram).
TEST(Volumes, CopySuffixVolumesNeedHeaderConfirmation) {
  RecordProperty("req", "SC-6|SC-13|ADR-0029");
  VolumeNamingRules rules;
  rules.copy_suffix = true;
  auto r = grouped({"Sylvanas.rar", "Sylvanas (2).rar", "Sylvanas (3).rar", "Sylvanas (4).rar",
                          "Sylvanas (5).rar", "Sylvanas.jpg"}, rules);
  ASSERT_EQ(r.volume_sets.size(), 1u);
  const auto& v = r.volume_sets[0];
  EXPECT_EQ(v.scheme, VolumeScheme::copy_suffix);
  EXPECT_TRUE(v.needs_header_confirmation);
  ASSERT_EQ(v.members.size(), 5u);
  EXPECT_EQ(v.members.front(), "Sylvanas.rar");
  EXPECT_EQ(v.members.back(), "Sylvanas (5).rar");
  EXPECT_TRUE(v.missing_indices.empty());
}

TEST(Volumes, LoneCopySuffixDuplicateIsNotASet) {
  RecordProperty("req", "SC-6|SC-13|ADR-0029");
  VolumeNamingRules rules;
  rules.copy_suffix = true;
  auto r = grouped({"wednesday-adult (1).zip"}, rules);
  EXPECT_TRUE(r.volume_sets.empty());
  EXPECT_EQ(r.singles.size(), 1u);
}

TEST(Volumes, NumericSplit) {
  auto r = grouped({"model.7z.001", "model.7z.002", "model.7z.003", "model.7z.004"});
  ASSERT_EQ(r.volume_sets.size(), 1u);
  EXPECT_EQ(r.volume_sets[0].scheme, VolumeScheme::split_numeric);
  EXPECT_EQ(r.volume_sets[0].members.size(), 4u);
}

TEST(Volumes, OldRarAndZipSplitHeads) {
  auto r = grouped({"a.rar", "a.r00", "a.r01", "b.z01", "b.z02", "b.zip"});
  ASSERT_EQ(r.volume_sets.size(), 2u);
  for (const auto& v : r.volume_sets) {
    if (v.scheme == VolumeScheme::rar_old) {
      EXPECT_EQ(v.members.front(), "a.rar");
      EXPECT_EQ(v.members.size(), 3u);
    } else {
      EXPECT_EQ(v.scheme, VolumeScheme::zip_split);
      EXPECT_EQ(v.members.back(), "b.zip");
    }
  }
  EXPECT_TRUE(r.singles.empty());
}

// ТЗ §13.2.2: source-specific naming is a profile decision, not a core rule.
TEST(Volumes, CopySuffixSchemeIsConfigurable) {
  RecordProperty("req", "SC-6|SC-13|ADR-0029");
  const std::vector<std::string> names{"Sylvanas.rar", "Sylvanas (2).rar", "Sylvanas (3).rar"};
  VolumeNamingRules off;
  off.copy_suffix = false;
  auto r = grouped(names, off);
  EXPECT_TRUE(r.volume_sets.empty());
  EXPECT_EQ(r.singles.size(), 3u);

  VolumeNamingRules rar_only;
  rar_only.copy_suffix = true;
  rar_only.copy_suffix_extensions = {"7z"};
  EXPECT_TRUE(grouped(names, rar_only).volume_sets.empty());
  VolumeNamingRules on;
  on.copy_suffix = true;
  EXPECT_EQ(grouped(names, on).volume_sets.size(), 1u);
  EXPECT_TRUE(grouped(names).volume_sets.empty());
}

TEST(Volumes, CopySuffixHeadAndBrowserOneHaveDistinctPositionsWithoutInventedGaps) {
  RecordProperty("req", "SC-6|SC-13|ADR-0029");
  VolumeNamingRules rules;
  rules.copy_suffix = true;
  const auto result = grouped({"X (8).rar", "X (3).rar", "X (1).rar", "X.rar"}, rules);
  ASSERT_EQ(result.volume_sets.size(), 1u);
  EXPECT_EQ(result.volume_sets[0].members, (std::vector<std::string>{"X.rar", "X (1).rar", "X (3).rar", "X (8).rar"}));
  EXPECT_TRUE(result.volume_sets[0].missing_indices.empty());
  EXPECT_TRUE(result.singles.empty());
}

TEST(Volumes, CopiesOfNumberedPiecesRemainSingleAndEveryFileHasExactlyOneOwner) {
  RecordProperty("req", "SC-6|SC-13|ADR-0029");
  VolumeNamingRules rules;
  rules.copy_suffix = true;
  const std::vector<std::string> names{"X.part1.rar", "X.part2.rar", "X.part2 (2).rar",
    "Y.rar", "Y.r00", "Y.r01", "Y (2).rar", "Y (2).r00", "Y (2).r01",
    "Z.7z.001", "Z.7z.002", "Z.7z (2).001", "Z.7z (2).002"};
  const auto result = grouped(names, rules);
  ASSERT_EQ(result.volume_sets.size(), 3u);
  EXPECT_EQ(result.unmerged_copies.size(), 6u);
  EXPECT_EQ(result.singles.size(), 6u);
  std::map<std::string, int> owners;
  for (const auto& group : result.volume_sets) {
    EXPECT_NE(group.scheme, VolumeScheme::copy_suffix);
    for (const auto& name : group.members) ++owners[name];
  }
  for (const auto& name : result.singles) ++owners[name];
  ASSERT_EQ(owners.size(), names.size());
  for (const auto& name : names) EXPECT_EQ(owners.at(name), 1) << name;
  for (const auto& name : result.unmerged_copies)
    EXPECT_NE(std::find(result.singles.begin(), result.singles.end(), name), result.singles.end());
}

TEST(Volumes, NumberedMembershipTakesPriorityOverAnotherSchemesHead) {
  RecordProperty("req", "SC-6|ADR-0029");
  const std::vector<std::string> names{"X.part1.rar", "X.part2.rar", "X.part1.r00", "X.part1.r01"};
  const auto result = grouped(names);
  std::map<std::string, int> owners;
  for (const auto& group : result.volume_sets)for (const auto& name : group.members) ++owners[name];
  for (const auto& name : result.singles) ++owners[name];
  ASSERT_EQ(owners.size(), names.size());
  for (const auto& name : names) EXPECT_EQ(owners.at(name), 1) << name;
}
