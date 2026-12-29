#pragma once
#include <filesystem>
#include <cstddef>
#include <optional>
#include <chrono>
#include <span>
#include <functional>

#include "am/foundation/result.hpp"

struct sqlite3;
struct sqlite3_stmt;
namespace am::db {
// Hypothesis: bounded contention budget, not a product latency requirement.
inline constexpr std::chrono::milliseconds default_busy_wait{10000};
// Configure before using the connection. SQLite owns the callback state until close.
Result<void> install_busy_handler(sqlite3*, std::chrono::milliseconds = default_busy_wait);
// Best effort on a writable connection. Never wait for a reader or writer.
// A short-lived checkpoint connection leaves the retry flag on its owner.
void try_truncate_wal(sqlite3* owner, sqlite3* side = nullptr) noexcept;
bool wal_truncation_pending(sqlite3* owner) noexcept;
Error sqlite_error(sqlite3*, std::string message_id, int sqlite_code);
// Recognizes SQLite and native VFS disk-full errors without classifying other I/O failures.
std::optional<Error> insufficient_space_error(sqlite3*, int sqlite_code);
enum class Step { row, done };
class ProgressHandler {
 public:
  ProgressHandler(ProgressHandler&&) noexcept;
  ~ProgressHandler();
  ProgressHandler(const ProgressHandler&) = delete;
 private:
  friend class Connection;
  explicit ProgressHandler(sqlite3*, int, std::function<bool()>);
  sqlite3* db_;
  std::unique_ptr<std::function<bool()>> interrupted_;
};
class Statement {
 public:
  Statement(Statement&&) noexcept;
  Statement& operator=(Statement&&) noexcept;
  ~Statement();
  Statement(const Statement&) = delete;
  Statement& operator=(const Statement&) = delete;
  Result<void> bind(int index, std::string_view);
  Result<void> bind(int index, std::int64_t);
  Result<void> bind(int index, double);
  Result<void> bind_blob(int index, std::span<const std::byte>);
  Result<void> bind_null(int index);
  // Reset execution for reuse. Callers rebind every parameter before the next step.
  Result<void> reset();
  Result<Step> step();
  bool is_null(int column) const noexcept;
  Result<std::string> text(int column) const;
  std::int64_t integer(int column) const noexcept;
  double real(int column) const noexcept;

 private:
  sqlite3_stmt* stmt_ = nullptr;
  explicit Statement(sqlite3_stmt*) noexcept;
  friend class Connection;
};
class Connection {
 public:
  static Result<Connection> open(const std::filesystem::path&, bool read_only = false,
                                 std::chrono::milliseconds busy_wait = default_busy_wait);
  // The owner must outlive the borrowed connection and all its statements.
  static Connection borrow(sqlite3*) noexcept;
  Connection(Connection&&) noexcept;
  Connection& operator=(Connection&&) noexcept;
  ~Connection();
  Connection(const Connection&) = delete;
  Connection& operator=(const Connection&) = delete;
  Result<Statement> prepare(std::string_view) const;
  Result<void> exec(std::string_view) const;
  Result<ProgressHandler> progress_handler(int interval, std::function<bool()> interrupted);
  Result<void> register_unicode_fold();
  static std::string read_uri(const std::filesystem::path&, bool immutable = false);
  static Result<Connection> open_readonly(const std::filesystem::path&, bool immutable);

 private:
  sqlite3* db_ = nullptr;
  bool owned_ = false;
  Connection(sqlite3*, bool) noexcept;
};
class Transaction {
 public:
  static Result<Transaction> begin(Connection&);
  Transaction(Transaction&&) noexcept;
  Transaction& operator=(Transaction&&) noexcept;
  ~Transaction();
  Transaction(const Transaction&) = delete;
  Transaction& operator=(const Transaction&) = delete;
  Result<void> commit();

 private:
  Connection* db_ = nullptr;
  explicit Transaction(Connection&) noexcept;
};
}  // namespace am::db
