#pragma once
#include <gtest/gtest.h>

#include "scratch.hpp"

namespace test_scratch {
class Listener final : public testing::EmptyTestEventListener {
  void OnTestStart(const testing::TestInfo& info) override {
    registry().producer = std::string(info.test_suite_name()) + "." + info.name();
  }
  void OnTestEnd(const testing::TestInfo& info) override { finish(!info.result()->Failed()); }
};
// Inline storage registers exactly once across all test translation units.
inline const bool installed = [] {
  testing::UnitTest::GetInstance()->listeners().Append(new Listener);
  return true;
}();
}  // namespace test_scratch
