#include <gtest/gtest.h>

#include "am/automation/command_registry.hpp"

using namespace am::automation;
using am::contracts::Idempotency;

namespace {
Command make(std::string id, CommandOrigin origin, CommandContext ctx = CommandContext::asset,
             CommandPermission perm = CommandPermission::read) {
  Command c;
  c.id = std::move(id);
  c.title = "t";
  c.origin = origin;
  c.contexts = ctx;
  c.permission = perm;
  c.run = [](const CommandInvocation& inv) -> am::Result<std::string> { return inv.args_json; };
  return c;
}
}  // namespace

TEST(CommandRegistry, RegisterInvokeAndFilter) {
  CommandRegistry r;
  ASSERT_TRUE(r.add(make("am.asset.export", CommandOrigin::builtin)).ok());
  ASSERT_TRUE(r.add(make("am.library.rebuild", CommandOrigin::builtin, CommandContext::library)).ok());
  EXPECT_EQ(r.for_context(CommandContext::asset).size(), 1u);
  auto res = r.invoke("am.asset.export", {R"({"x":1})"});
  ASSERT_TRUE(res.ok());
  EXPECT_EQ(*res, R"({"x":1})");
  EXPECT_FALSE(r.invoke("nope", {}).ok());
}

TEST(CommandRegistry, PluginsCannotReplaceOrSquatBuiltins) {  // spec 10.9.3
  CommandRegistry r;
  ASSERT_TRUE(r.add(make("am.asset.export", CommandOrigin::builtin)).ok());
  EXPECT_FALSE(r.add(make("am.asset.export", CommandOrigin::plugin)).ok());
  EXPECT_FALSE(r.add(make("am.asset.other", CommandOrigin::plugin)).ok());
  EXPECT_TRUE(r.add(make("x.acme.ctb_preview", CommandOrigin::plugin)).ok());
  EXPECT_EQ(r.find("x.acme.ctb_preview")->origin, CommandOrigin::plugin);
}

// spec §11.1.3 / criterion 79: a scenario or LLM with a lower grant is rejected
// before the handler runs, so nothing is written.
TEST(CommandRegistry, GrantedPermissionLevelIsEnforced) {
  RecordProperty("req", "K-79|NFR-14.6.4");  // A8-009
  CommandRegistry r;
  bool ran = false;
  auto c = make("am.asset.set_tags", CommandOrigin::builtin, CommandContext::asset, CommandPermission::modify);
  c.run = [&](const CommandInvocation&) -> am::Result<std::string> { ran = true; return std::string("{}"); };
  ASSERT_TRUE(r.add(std::move(c)).ok());
  ASSERT_TRUE(r.add(make("am.search", CommandOrigin::builtin, CommandContext::global)).ok());

  auto denied = r.invoke_as("am.asset.set_tags", {}, CommandPermission::prepare);
  ASSERT_FALSE(denied.ok());
  EXPECT_EQ(denied.error().code, am::Errc::permission_denied);
  EXPECT_FALSE(ran);

  EXPECT_TRUE(r.invoke_as("am.search", {}, CommandPermission::read).ok());
  EXPECT_TRUE(r.invoke_as("am.asset.set_tags", {}, CommandPermission::modify).ok());
  EXPECT_TRUE(ran);
}

TEST(CommandRegistry, OpIdRequiredForOpIdIdempotentCommands) {  // spec §11.3.6
  CommandRegistry r;
  auto c = make("am.import.run", CommandOrigin::builtin, CommandContext::global, CommandPermission::modify);
  c.idempotency = Idempotency::by_op_id;
  ASSERT_TRUE(r.add(std::move(c)).ok());
  EXPECT_FALSE(r.invoke("am.import.run", {}).ok());
  CommandInvocation inv;
  inv.op_id = "0192f5e0-0000-7000-8000-000000000001";
  EXPECT_TRUE(r.invoke("am.import.run", inv).ok());
}

// A6-009. Exceptions stop at the registry boundary, and returned errors retain their context.
TEST(CommandRegistry, HandlerFailureIsStructuredAndRegistryRemainsUsable) {
  RecordProperty("req", "ADR-0032");
  CommandRegistry registry;
  auto command = make("am.test.failure", CommandOrigin::builtin);
  command.run = [](const CommandInvocation& inv) -> am::Result<std::string> {
    if (inv.op_id == "allocation") throw std::bad_alloc{};
    if (inv.op_id == "exception") throw std::runtime_error("Handler failed");
    if (inv.op_id == "unknown") throw 7;
    return am::Error::make(am::Errc::conflict, "Returned error").id("test.returned").for_job("job");
  };
  ASSERT_TRUE(registry.add(std::move(command)));
  for (const auto id : {"exception", "allocation", "unknown", "returned"}) {
    const auto result = registry.invoke("am.test.failure", {"{}", id});
    ASSERT_FALSE(result);
    if (std::string_view(id) == "returned") {
      EXPECT_EQ(result.error().message_id, "test.returned");
      EXPECT_EQ(result.error().ctx.job_id, "job");
    } else {
      const auto expected = std::string_view(id) == "allocation" ? am::Errc::resource_exhausted : am::Errc::internal;
      EXPECT_EQ(result.error().code, expected);
      EXPECT_EQ(result.error().message_id, am::errc_name(expected));
    }
  }
}
// A6-016. Granted privilege and an operation ID do not confirm dangerous operations.
TEST(CommandRegistry, ConfirmationAndScenarioAvailabilityAreIndependent) {
  RecordProperty("req", "ADR-0027");
  CommandRegistry registry;
  auto dangerous = make("am.test.dangerous", CommandOrigin::builtin);
  dangerous.dangerous = true;
  unsigned calls = 0;
  dangerous.run = [&](const auto&) -> am::Result<std::string> { ++calls; return std::string("{}"); };
  auto interactive = dangerous;
  interactive.id = "am.test.interactive";
  interactive.dangerous = false;
  interactive.scriptable = false;
  ASSERT_TRUE(registry.add(std::move(dangerous)));
  ASSERT_TRUE(registry.add(std::move(interactive)));
  EXPECT_FALSE(registry.invoke("am.test.dangerous", {}));
  EXPECT_FALSE(registry.invoke_as("am.test.dangerous", {}, CommandPermission::modify));
  EXPECT_FALSE(registry.invoke_as("am.test.interactive", {}, CommandPermission::modify));
  EXPECT_EQ(calls, 0u);
  auto denied = registry.invoke_as("am.test.interactive", {}, CommandPermission::modify, Confirmation::granted);
  ASSERT_FALSE(denied);
  EXPECT_EQ(denied.error().message_id, "am.permission_denied");
  EXPECT_TRUE(registry.invoke("am.test.dangerous", {}, Confirmation::granted));
  EXPECT_TRUE(registry.invoke_as("am.test.dangerous", {}, CommandPermission::modify, Confirmation::granted));
  EXPECT_TRUE(registry.invoke("am.test.interactive", {}));
  EXPECT_EQ(calls, 3u);
}
