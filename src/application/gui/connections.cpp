#include "connections.hpp"
#include "translations.hpp"
#include "am/storage/library/library.hpp"
#include <QFile>

am::Result<query::Json> LibrarySet::run(const query::MultiQuery& request, const query::Json& input,
                                        std::stop_token stop) const {
  query::OpenPolicy policy;
  policy.open = [readers = handles](const auto& ref, auto) { return readers.at(ref.library_id); };
  query::Execution exec{stop, {}, {}, true};
  exec.include_attention = true;
  return request.run(refs, input, exec, policy);
}

Connections::Connections(QObject* parent) : QObject(parent) {
  connect(&timer, &QTimer::timeout, this, &Connections::poll);
  timer.start(5000);  // Same polling hypothesis as the current library.
}
Connections::~Connections() {
  for (auto& [id, item] : entries) item.stop.request_stop();
  workers.clear();
  workers.waitForDone();
}

void Connections::sync(const app::LibraryList& list, bool retryFailed) {
  std::erase_if(entries, [&](auto& pair) {
    const auto& item = pair.second;
    for (const auto& ref : list.entries)
      if (ref.library_id == pair.first && ref.path == item.ref.path) return false;
    auto stop = item.stop;
    stop.request_stop();
    return true;
  });
  for (const auto& ref : list.entries) {
    auto [it, added] = entries.try_emplace(ref.library_id);
    auto& item = it->second;
    if (added) item.ref = ref;
    if (added || (retryFailed && !item.error.isEmpty())) start(item);
  }
  emit changed();
}

void Connections::adopt(const query::LibraryRef& ref, query::OpenPolicy::Reader handle) {
  auto& entry = entries[ref.library_id];
  entry.stop.request_stop();
  entry = Entry{ref, std::move(handle), {}, {}, false};
}
void Connections::retry(const std::string& id) {
  auto it = entries.find(id);
  if (it != entries.end() && !it->second.error.isEmpty()) {
    start(it->second);
    emit changed();
  }
}
void Connections::start(Entry& item) {
  item.stop.request_stop();
  item.stop = {};
  item.error.clear();
  workers.start([this, ref = item.ref, token = item.stop.get_token(), options = policy] {
    auto result = query::open_libraries({ref}, token, options);
    if (token.stop_requested()) return;
    const auto handle = result ? result->front().handle : nullptr;
    auto failure = result ? result->front().message_id : result.error().message_id;
    QMetaObject::invokeMethod(this, [this, token, ref, handle, failure] {
      if (token.stop_requested()) return;
      auto& entry = entries.at(ref.library_id);
      entry.reader = handle;
      if (handle) entry.ref.name = handle->config().name;
      else entry.error = guiMessage(failure);
      emit changed();
    }, Qt::QueuedConnection);
  });
}

bool Connections::opening(const std::string& id) const {
  auto it = entries.find(id);
  return it != entries.end() && !it->second.reader && it->second.error.isEmpty();
}
LibrarySet Connections::available() const {
  LibrarySet set;
  for (const auto& [id, item] : entries) {
    if (!item.reader) continue;
    set.refs.push_back(item.ref);
    set.handles.emplace(id, item.reader);
  }
  return set;
}
QString Connections::reason(const std::string& id) const {
  auto it = entries.find(id);
  if (it == entries.end() || (!it->second.reader && it->second.error.isEmpty())) return tr("Opening…");
  return it->second.error;
}

// Probe only the identity file of live connections. Do not reopen databases
// or touch failed paths until the user requests discovery again.
void Connections::poll() {
  for (auto& [id, item] : entries) {
    if (!item.reader || item.checking) continue;
    item.checking = true;
    workers.start([this, ref = item.ref, token = item.stop.get_token()] {
      QFile input(QString::fromStdU16String((ref.path / "am-library.toml").u16string()));
      std::string failure, name;
      if (!input.open(QIODevice::ReadOnly)) failure = "am.library.not_found";
      else {
        auto config = am::library::Library::parse_config(input.readAll().toStdString());
        if (!config) failure = config.error().message_id;
        else if (config->library_id != ref.library_id) failure = "am.query.wrong_library";
        else name = config->name;
      }
      QMetaObject::invokeMethod(this, [this, token, ref, name, failure] {
        if (token.stop_requested()) return;
        auto& entry = entries.at(ref.library_id);
        entry.checking = false;
        if (!failure.empty()) {
          entry.reader.reset();
          entry.error = guiMessage(failure);
          emit lost(QString::fromStdString(ref.library_id));
        } else if (entry.ref.name != name) entry.ref.name = name;
        else return;
        emit changed();
      }, Qt::QueuedConnection);
    });
  }
}
