#include "am/services/catalog/libraries.hpp"
#include "am/storage/library/library.hpp"

#include <algorithm>
#include <condition_variable>
#include <mutex>
#include <thread>

namespace am::catalog::query {
namespace {
using State = LibraryState;

Result<OpenPolicy::Reader> discover(const LibraryRef& ref) {
  library::OpenOptions options;
  options.mode = library::Mode::read_only;
  // A normal SQLite WAL reader may create -shm and -wal on a writable
  // volume. Use the storage layer's immutable reader for a quiescent library.
  // A live writer or pending WAL needs the regular read-only snapshot.
  options.capabilities.emplace().writable = false;
  auto lib = library::Library::open(ref.path, options);
  if (lib && (lib->owner().locked ||
              lib->database_info(library::DatabaseKind::index).reason == "wal_pending" ||
              lib->database_info(library::DatabaseKind::userdata).reason == "wal_pending" ||
              lib->database_info(library::DatabaseKind::state).reason == "wal_pending")) {
    options.capabilities.reset();
    lib = library::Library::open(ref.path, options);
  }
  if (!lib) return lib.error();
  return std::make_shared<const library::Library>(std::move(*lib));
}

OpenedLibrary inspect(LibraryRef ref, std::stop_token stop, OpenPolicy::Reader supplied) {
  auto skip = [&](State state, std::string message) {
    return OpenedLibrary{ref, state, std::move(message), {}, {}};
  };
  auto result = supplied ? Result<OpenPolicy::Reader>(std::move(supplied)) : discover(ref);
  if (!result) {
    auto code = result.error().code;
    auto state = code == Errc::unsupported ? State::unsupported_version :
                 code == Errc::corrupt_data ? State::damaged : State::offline;
    if (code == Errc::not_found) {
      std::error_code ec;
      if (std::filesystem::is_directory(ref.path, ec)) state = State::damaged;
    }
    return skip(state, result.error().message_id);
  }
  const auto& lib = *result;
  if (lib->mode() != library::Mode::read_only) return skip(State::damaged, "am.invalid_argument");
  if (!ref.library_id.empty() && lib->config().library_id != ref.library_id)
    return skip(State::wrong_library, "am.query.wrong_library");
  ref.library_id = lib->config().library_id;
  ref.name = lib->config().name;
  for (auto db : {library::DatabaseKind::userdata, library::DatabaseKind::state}) {
    auto state = lib->database_info(db).state;
    if (state == library::DatabaseState::newer) return skip(State::unsupported_version, "am.library.db_version");
    if (state != library::DatabaseState::ok) return skip(State::damaged, "am.library.db_error");
  }
  auto service = Service::open(*lib);
  if (!service) return skip(State::index_unusable, service.error().message_id);
  auto stamp = service->stamp({stop, {}});
  if (!stamp) return skip(State::index_unusable, stamp.error().message_id);
  return {std::move(ref), State::available, {}, std::move(*stamp), std::move(*service)};
}

// No file system calls under this lock. Workers may outlive a cancelled or
// expired request, including a network call that never returns. They own all
// their data and keep the admission gate alive until the OS call completes.
struct Gate {
  std::mutex mutex;
  std::condition_variable_any changed;
  std::vector<LibraryRef> busy;
  bool free(const LibraryRef& ref) const {
    return std::ranges::none_of(busy, [&](const auto& other) {
      return ref.path == other.path || (!ref.library_id.empty() && ref.library_id == other.library_id);
    });
  }
};
struct Attempt {
  std::optional<OpenedLibrary> result;
  std::stop_source stop;
};
}  // namespace

std::string_view state_name(LibraryState state) {
  switch (state) {
    case State::available: return "available";
    case State::offline: return "offline";
    case State::wrong_library: return "wrong_library";
    case State::damaged: return "damaged";
    case State::unsupported_version: return "unsupported_version";
    case State::index_unusable: return "index_unusable";
  }
  return "offline";
}

Result<std::vector<OpenedLibrary>> open_libraries(const std::vector<LibraryRef>& refs,
                                                  std::stop_token stop, const OpenPolicy& policy) {
  try {
    static const auto shared = std::make_shared<Gate>();
    const auto gate = shared;
    const auto deadline = std::chrono::steady_clock::now() + policy.timeout;
    std::vector<std::shared_ptr<Attempt>> attempts(refs.size());
    std::vector<OpenedLibrary> result;
    for (const auto& ref : refs)
      result.push_back({ref, State::offline, "am.query.open_timeout", {}, {}});
    std::vector<bool> done(refs.size());
    std::unique_lock lock(gate->mutex);
    std::size_t remaining = refs.size();
    while (remaining && !stop.stop_requested()) {
      for (std::size_t i = 0; i < refs.size(); ++i) {
        if (done[i] || attempts[i] || !gate->free(refs[i])) continue;
        auto attempt = attempts[i] = std::make_shared<Attempt>();
        gate->busy.push_back(refs[i]);
        try {
          std::thread([gate, attempt, ref = refs[i], open = policy.open] {
            OpenedLibrary opened{ref, State::offline, "am.io_error", {}, {}};
            try {
              const auto token = attempt->stop.get_token();
              auto supplied = open ? open(ref, token) : nullptr;
              if (!token.stop_requested()) opened = inspect(ref, token, std::move(supplied));
            } catch (...) { /* The failure is local to this library. */ }
            {
              std::lock_guard guard(gate->mutex);
              std::erase_if(gate->busy, [&](const auto& item) { return item.path == ref.path; });
              attempt->result.emplace(std::move(opened));
            }
            gate->changed.notify_all();
          }).detach();
        } catch (...) {
          gate->busy.pop_back();
          throw;
        }
      }
      for (std::size_t i = 0; i < refs.size(); ++i) {
        if (done[i] || !attempts[i] || !attempts[i]->result) continue;
        result[i] = std::move(*attempts[i]->result);
        done[i] = true;
        --remaining;
        if (policy.on_ready) {
          lock.unlock();
          policy.on_ready(result[i]);
          lock.lock();
        }
      }
      if (!remaining || std::chrono::steady_clock::now() >= deadline) break;
      gate->changed.wait_until(lock, stop, deadline, [&] {
        for (std::size_t i = 0; i < refs.size(); ++i)
          if (!done[i] && (attempts[i] ? attempts[i]->result.has_value() : gate->free(refs[i]))) return true;
        return false;
      });
    }
    lock.unlock();
    for (std::size_t i = 0; i < refs.size(); ++i)
      if (!done[i] && attempts[i]) attempts[i]->stop.request_stop();
    if (stop.stop_requested()) return Error::make(Errc::cancelled, "Cancelled").id("am.cancelled");
    return result;
  } catch (...) {
    return Error::make(Errc::resource_exhausted, "Library open failed").id("am.catalog.error");
  }
}
}  // namespace am::catalog::query
