#pragma once

#include <sqlite3.h>

#include <utility>

#include "userdata_internal.hpp"

namespace am::metadata::userdata {
// A Library owns one serialized userdata connection. SQLite locks individual
// calls on it, but another caller must not join an editor's transaction between
// statements. Use the connection's own recursive mutex, shared across services.
class UserdataLock {
 public:
  explicit UserdataLock(sqlite3* raw) {
    if (!raw) userdata::fail("am.query.userdata_unavailable", Errc::incomplete);
    mutex_ = sqlite3_db_mutex(raw);
    sqlite3_mutex_enter(mutex_);
  }
  UserdataLock(const UserdataLock&) = delete;
  UserdataLock& operator=(const UserdataLock&) = delete;
  void release() {
    if (mutex_) sqlite3_mutex_leave(std::exchange(mutex_, nullptr));
  }
  ~UserdataLock() { release(); }

 private:
  sqlite3_mutex* mutex_ = nullptr;
};

template <class T, class F>
Result<T> guarded(F f) {
  try {
    return f();
  } catch (const Error& e) {
    return e;
  } catch (const std::bad_alloc&) {
    return Error::make(Errc::resource_exhausted, "Allocation failed").id("am.db.out_of_memory");
  } catch (const std::exception&) {
    return Error::make(Errc::invalid_argument, "Invalid metadata").id("am.metadata.invalid_value");
  }
}
}  // namespace am::metadata::userdata
