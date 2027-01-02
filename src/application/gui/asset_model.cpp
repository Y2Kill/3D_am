#include "translations.hpp"
#include "am/application/catalog_session.hpp"
#include "asset_model.hpp"
#include "am/foundation/tag_key.hpp"
#include "window.hpp"
#include <utility>
#include <QCoreApplication>
#include <QTextDocument>
#include "job_center.hpp"
#include <QLocale>
#include <QDir>
#include <algorithm>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>
#include <charconv>
#include <cstring>
#include <cstdint>
#include <map>
#include <type_traits>
#include <system_error>
#include <QPointer>
#include <QTimer>

namespace {
using Session = am::application::CatalogSession;
using Json = Session::Document;
QString text(const Json& v) { return v.is_string() ? QString::fromStdString(v.get<std::string>()) : QString(); }
QStringList strings(const Json& list) {
  QStringList result;
  for (const auto& value : list) result.append(text(value));
  return result;
}
QString reason(const std::string& why) {
  if (why == "no_image") return AssetListModel::tr("No image");
  if (why == "too_large") return AssetListModel::tr("Image exceeds the decoding limits");
  if (why == "unsupported") return AssetListModel::tr("Unsupported image format");
  return AssetListModel::tr("Cannot decode the image");
}
Cover asCover(const am::application::Thumbnail& result, Cover::Kind kind) {
  const auto& r = result.pixels;
  QImage image(reinterpret_cast<const uchar*>(r.rgba.data()), r.width, r.height, QImage::Format_RGBA8888);
  return Cover{image.copy(), {}, result.cache_hit, kind};
}
struct Page {
  QList<AssetRow> rows;
  std::string cursor;
};
Page unpack(const Json& reply, const LibrarySet& set = {}) {
  Page page;
  for (const auto& r : reply.at("rows")) {
    AssetRow a;
    a.library = text(r.at("library_id"));
    for (const auto& ref : set.refs) if (ref.library_id == a.library.toStdString()) {
      a.root = QString::fromStdU16String(ref.path.u16string());
      a.libraryName = ref.name.empty() ? QDir(a.root).dirName() : QString::fromStdString(ref.name);
      break;
    }
    a.id = text(r.at("asset_id"));
    a.title = text(r.at("title"));
    if (a.title.trimmed().isEmpty() || a.title == a.id) a.title = AssetListModel::tr("Unknown asset · %1").arg(a.id);
    a.formats = strings(r.at("formats")).join(", ").toUpper();
    a.files = r.at("file_count").get<qint64>();
    a.bytes = text(r.at("content_bytes"));
    a.created = text(r.at("created_at"));
    a.health = text(r.at("health"));
    a.incomplete = r.at("incomplete").get<bool>();
    a.trashed = r.at("in_trash").get<bool>();
    a.marked = r.contains("attention_note");
    if (a.marked && !r.at("attention_note").is_null()) a.note = text(r.at("attention_note"));
    a.suggestions = r.at("suggestion_count").get<qint64>() > 0;
    const auto sources = r.at("source_count").get<qint64>();
    if (sources) a.source = text(r.at("sources").at(0));
    if (sources > 1) a.source += QStringLiteral(" +%1").arg(sources - 1);
    page.rows.append(std::move(a));
  }
  if (!reply.at("next_cursor").is_null()) page.cursor = reply.at("next_cursor").get<std::string>();
  return page;
}
AssetDetails unpackDetails(const Json& r, const std::shared_ptr<const TagKeys>& sensitive) {
  AssetDetails d;
  if (r.at("type") != "asset") return d;
  if (sensitive && r.at("tags").is_array()) {
    d.sensitive = sensitive;
    d.known = true;
    for (const auto& tag : r.at("tags")) {
      auto key = am::unicode::tag_search_key(tag.get_ref<const std::string&>());
      if (!key) { d.known = false; break; }
      d.confirmed.insert(std::move(*key));
    }
  }
  auto tags = strings(r.at("tags"));
  for (const auto& tag : strings(r.at("suggested_tags"))) tags.append("? " + tag);
  d.tags = tags.join(", ");
  QStringList paths;
  for (const auto& category : r.at("categories")) {
    paths.append(strings(category).join(" / "));
    d.paths.append("category/" + QString::fromStdString(category.dump()));
  }
  d.categories = paths.join(", ");
  d.description = text(r.at("description"));
  d.modified = text(r.at("modified_at"));
  d.health = text(r.at("health_detail"));
  return d;
}

// Each thread owns its reader, including its destruction. Expired queued work
// is removed before scheduling the next viewport.
// One session per library: a mixed page alternates between them.
using Sessions = std::map<QString, Session>;

class Queue {
  struct Task {
    std::stop_token stop;
    std::function<void(Sessions&, quint64&)> execute;
  };
  std::mutex mutex;
  std::condition_variable_any changed;
  std::deque<Task> tasks;
  quint64 active = 0;
  std::vector<std::jthread> workers;
public:
  explicit Queue(int threads = 1) {
    for (int i = 0; i < threads; ++i) workers.emplace_back([this](std::stop_token quit) {
      Sessions sessions;
      quint64 epoch = 0;
      while (!quit.stop_requested()) {
        std::unique_lock lock(mutex);
        if (!changed.wait(lock, quit, [&] { return epoch != active || !tasks.empty(); })) return;
        if (epoch != active) {
          epoch = active;
          lock.unlock();
          sessions.clear();
          continue;
        }
        auto task = std::move(tasks.front());
        tasks.pop_front();
        lock.unlock();
        if (!task.stop.stop_requested()) task.execute(sessions, epoch);
      }
    });
  }
  void reset(quint64 epoch) {
    std::lock_guard lock(mutex);
    tasks.clear();
    active = epoch;
    changed.notify_all();
  }
  void prune() {
    std::lock_guard lock(mutex);
    std::erase_if(tasks, [](const Task& t) { return t.stop.stop_requested(); });
  }
  void add(std::stop_token token, auto work) {
    std::lock_guard lock(mutex);
    tasks.push_back({token, std::move(work)});
    changed.notify_one();
  }
};
}  // namespace

struct AssetListModel::Readers {
  bool safe;
  // Accessed only by the page worker. The session never crosses threads.
  std::optional<Page> firstPage;
  QString firstKey, firstDir;
  // Keep a session per worker across filters, invalidate replies on every request.
  quint64 libraryEpoch = 0;
  // Viewport sessions may point to a disconnected drive, so they also follow
  // the set of connected libraries. A plain search keeps them open.
  quint64 viewEpoch = 0;
  std::map<std::string, query::OpenPolicy::Reader> viewed;
  Queue pages, counts, info, views, thumbs{4};  // Hypothesis from T-087.
  Queue modelWork;
  quint64 modelEpoch = 0;
#ifdef AM_WITH_RENDER3D
  bool modelDisk = false;
#else
  bool modelDisk = true;
#endif
  explicit Readers(bool readOnly) : safe(readOnly) {}

  // The worker builds a value. Only the queued completion may access the model.
  void run(AssetListModel* model, Queue& queue, QString kind, std::stop_token token,
           auto read, auto complete, auto error, QString source = {}) {
    const auto epoch = model->generation;
    auto connectionEpoch = &queue == &views || &queue == &thumbs ? viewEpoch : libraryEpoch;
    const bool multi = !model->activeQuery.is_null() && model->activeQuery.value("scope", "library") == "all";
    const bool foreign = !source.isEmpty() && source != model->libraryId;
    bool disk = !safe && !foreign;
    if (&queue == &modelWork) {
      connectionEpoch = modelEpoch;
      disk = disk && modelDisk;
    }
    auto root = model->path;
    if (foreign) {
      for (const auto& ref : model->sources.refs)
        if (ref.library_id == source.toStdString()) root = QString::fromStdU16String(ref.path.u16string());
    }
    queue.add(token, [=, hook = model->beforeRead, opening = model->beforeOpen, id = foreign ? source : model->libraryId](Sessions& sessions, quint64& opened) {
      QElapsedTimer elapsed;
      elapsed.start();
      auto deliver = [=](auto apply) {
        AM_LOG(debug, "gui", "catalog.query", "Catalog query finished",
               {{"kind", kind.toStdString()}, {"duration_ms", std::int64_t(elapsed.elapsed())}});
        QMetaObject::invokeMethod(model, [=, apply = std::move(apply)]() mutable {
          if (epoch == model->generation && !token.stop_requested()) apply();
        }, Qt::QueuedConnection);
      };
      try {
        if (hook) hook(kind, token);
        if (token.stop_requested()) return;
        if constexpr (std::is_invocable_v<decltype(read), Session*, std::stop_token>) {
          if (multi) {
            auto value = read(nullptr, token);
            deliver([complete, value = std::move(value)]() mutable { complete(std::move(value)); });
            return;
          }
        }
        if (opened != connectionEpoch) sessions.clear();
        auto reader = sessions.find(id);
        if (reader == sessions.end()) {
          am::application::CatalogOptions options;
          options.disk_cache = disk;
          if (opening) opening(kind);
          auto session = Session::open(root.toStdU16String(), options, token);
          if (!session) throw session.error();
          if (session->library_id() != id.toStdString()) {
            deliver([=] { error(tr("The library at this location has changed."), false); });
            return;
          }
          reader = sessions.emplace(id, std::move(*session)).first;
          opened = connectionEpoch;
        }
        auto value = [&] {
          if constexpr (std::is_invocable_v<decltype(read), Session*, std::stop_token>)
            return read(&reader->second, token);
          else return read(reader->second, token);
        }();
        deliver([complete, value = std::move(value)]() mutable { complete(std::move(value)); });
      } catch (const am::Error& e) {
        if (e.code != am::Errc::cancelled && e.message_id != "am.cancelled")
          AM_LOG(warning, "gui", "catalog.error", "Catalog read failed", {}, &e);
        auto msg = guiMessage(e);
        const bool staleCursor = e.message_id == "am.query.cursor_stale";
        deliver([=] { error(msg, staleCursor); });
      } catch (...) {
        deliver([=] { error(tr("Cannot read the catalog."), false); });
      }
    });
  }
};

namespace {
template<class T> T take(am::Result<T> result) {
  if (!result) throw result.error();
  return std::move(*result);
}
Json basicQuery(const QString& sort, const QString& dir) {
  return {{"v", 1}, {"scope", "library"}, {"trash", "exclude"}, {"where", nullptr},
          {"sort", {{"key", sort.toStdString()}, {"dir", dir.toStdString()}}}};
}
QStringList labels() {
  return {AssetListModel::tr("Title"), AssetListModel::tr("Formats"), AssetListModel::tr("Files"),
          AssetListModel::tr("Size"), AssetListModel::tr("Source"), AssetListModel::tr("Added"),
          AssetListModel::tr("Tags"), AssetListModel::tr("Category"), AssetListModel::tr("Description"),
          AssetListModel::tr("ID"), AssetListModel::tr("Modified"), AssetListModel::tr("Thumbnail"),
          AssetListModel::tr("Changes"), AssetListModel::tr("Library")};
}
}  // namespace

std::unique_ptr<AssetListModel> AssetListModel::prepare(const WindowOptions& options) {
  auto model = std::make_unique<AssetListModel>(options.safe, nullptr);
  auto* self = model.get();
  auto* pool = self->readers.get();
  const auto stop = self->queryStop.get_token();
  // Reserve generation one. A manual open clears the model before inspection,
  // so its first page always belongs to a subsequent generation.
  pool->pages.reset(1);
  pool->pages.add(stop, [self, pool, stop, options, limit = self->pageSize](Sessions& sessions, quint64&) {
    options.record("settings_begin");
    auto settings = readSettings(options.executableDir, options.configDir, options.safe);
    const auto& data = settings.data;
    QString path = options.initialLibrary, expected;
    if (path.isEmpty() && !data.startup_library.empty()) {
      for (const auto& ref : settings.libraries.entries) {
        if (ref.library_id != data.startup_library) continue;
        path = QString::fromStdU16String(ref.path.u16string());
        expected = QString::fromStdString(ref.library_id);
        break;
      }
    } else if (path.isEmpty() && !data.last_id.empty() && data.library_id == data.last_id) {
      auto root = data.library_path;
      if (root.is_relative() && settings.location.source == app::ConfigSource::portable)
        root = settings.location.executable_dir / root;
      if (root.is_absolute()) {
        path = QString::fromStdU16String(root.lexically_normal().u16string());
        expected = QString::fromStdString(data.last_id);
      }
    }
    app::Workspace space;
    if (!options.safe && data.spaces.contains(data.active)) space = data.spaces.at(data.active);
    if (data.last_layout) space = *data.last_layout;
    options.record("settings_end");
    QMetaObject::invokeMethod(self, [self, settings = std::move(settings), path, expected, stop]() mutable {
      if (stop.stop_requested()) return;
      self->initialPath = path;
      self->expectedId = expected;
      self->initialSettings.emplace(std::move(settings));
      emit self->startupChanged();
    }, Qt::QueuedConnection);
    if (path.isEmpty() || stop.stop_requested()) return;
    options.record("open_begin");
    if (options.beforeInspect) options.beforeInspect();
    if (stop.stop_requested()) return;
    const auto snapshot = inspect(path, false, expected, options.safe);
    options.record("inspect_end");
    if (stop.stop_requested()) return;
    if (snapshot.error.isEmpty() && snapshot.index == Snapshot::Index::ready) {
      try {
        app::CatalogOptions opts;
        opts.disk_cache = !options.safe;
        auto session = take(Session::open(path.toStdU16String(), opts, stop));
        if (session.library_id() == snapshot.id.toStdString()) {
          pool->firstKey = QString::fromStdString(space.sort_key);
          pool->firstDir = QString::fromStdString(space.sort_dir);
          auto page = take(session.page(basicQuery(pool->firstKey, pool->firstDir), limit, {}, stop, true));
          pool->firstPage = unpack(page);
          sessions.emplace(snapshot.id, std::move(session));
          options.record("prefetch_end");
        }
      } catch (...) {
        // A failed speculative read falls back to the normal error-reporting path.
        pool->firstPage.reset();
      }
    }
    if (stop.stop_requested()) return;
    QMetaObject::invokeMethod(self, [self, snapshot, stop] {
      if (stop.stop_requested()) return;
      self->initialSnapshot = snapshot;
      emit self->startupChanged();
    }, Qt::QueuedConnection);
  });
  return model;
}

QString AssetRow::editText() const {
  if (edit == Dirty) return AssetListModel::tr("Unsaved changes");
  if (edit == Waiting) return AssetListModel::tr("Waiting for bulk edit");
  if (edit == Writing) return AssetListModel::tr("Writing or waiting");
  if (edit == Failed) return AssetListModel::tr("Write failed. Retry or discard the draft.");
  return {};
}

void AssetListModel::setEdit(const QString& id, AssetRow::Edit state) {
  if (state == AssetRow::Clean) edits.remove(id);
  else edits[id] = state;
  for (int i = 0; i < rowCount(); ++i) {
    if (rows.at(i).library != libraryId || rows.at(i).id != id) continue;
    rows[i].edit = state;
    emit dataChanged(index(i, Title), index(i, Changes));
    break;
  }
}

QString AssetRow::healthLabel(const QString& value) {
  if (value == "ok") return AssetListModel::tr("OK");
  if (value == "warn") return AssetListModel::tr("Warning");
  if (value == "corrupt") return AssetListModel::tr("Corrupt");
  if (value == "missing") return AssetListModel::tr("Missing");
  return AssetListModel::tr("Unsupported");
}
QStringList AssetRow::statuses() const {
  QStringList result;
  if (health != "ok") result << healthLabel(health);
  if (incomplete) result << AssetListModel::tr("Incomplete");
  if (marked) result << AssetListModel::tr("Marked for attention");
  if (suggestions) result << AssetListModel::tr("Suggestions");
  if (trashed) result << AssetListModel::tr("In trash");
  return result;
}
QString plainTip(const QString& text) {
  return Qt::mightBeRichText(text) ? Qt::convertFromPlainText(text) : text;
}
QString dataSizeText(double bytes, std::optional<quint64> done) {
  // Both operands use the unit of the total, including just below a boundary.
  const QLocale locale(QLocale::English);
  if (bytes < 1000) {
    const auto value = AssetListModel::tr("%1 B").arg(locale.toString(bytes, 'f', 0));
    return done ? AssetListModel::tr("%1 of %2").arg(locale.toString(*done), value) : value;
  }
  const double divisor = bytes >= 1e9 ? 1e9 : bytes >= 1e6 ? 1e6 : 1e3;
  auto number = [&](double n) {
    if (n > 0 && n / divisor < 0.01) return AssetListModel::tr("<%1").arg(locale.toString(0.01, 'f', 2));
    return locale.toString(n / divisor, 'f', 2);
  };
  const auto unit = bytes >= 1e9 ? AssetListModel::tr("%1 GB") :
                    bytes >= 1e6 ? AssetListModel::tr("%1 MB") : AssetListModel::tr("%1 KB");
  const auto total = unit.arg(number(bytes));
  return done ? AssetListModel::tr("%1 of %2").arg(number(double(*done)), total) : total;
}

QString AssetRow::sizeText() const {
  bool ok = false;
  const auto size = bytes.toULongLong(&ok);
  if (!ok) return QStringLiteral("—");
  return dataSizeText(double(size));
}
QString AssetRow::summary() const {
  auto state = statuses();
  if (state.isEmpty()) state << AssetListModel::tr("OK");
  return AssetListModel::tr("%1\n%2\nFiles: %3\nSize: %4\nAdded: %5\nStatus: %6")
      .arg(title, formats, QLocale().toString(files), sizeText(), localTime(created), state.join(", "));
}

struct AssetListModel::Models {
  int first = 0, last = -1, active = -1;
  bool drawing = false, unavailable = false;
  std::stop_source stop;
  QSet<const QObject*> foreground;
  QHash<QString, QString> refusals;
};

AssetListModel::AssetListModel(bool safe, QObject* parent)
    : QAbstractTableModel(parent), readers(std::make_unique<Readers>(safe)),
      images(64 * 1024) {  // Hypothesis: 64 MiB in KiB, including a minimum cost for misses.
  models = std::make_unique<Models>();
#ifdef AM_PROJECT_PICTURES
  projectCache = am::application::make_project_cache();
#endif
}
AssetListModel::~AssetListModel() {
  batchStop.request_stop();
  queryStop.request_stop();
  viewStop.request_stop();
  for (auto& request : pending) request.request_stop();
  cancelModel();
  readers.reset();
}
int AssetListModel::rowCount(const QModelIndex& p) const { return p.isValid() ? 0 : loaded() - staged; }
int AssetListModel::columnCount(const QModelIndex& p) const { return p.isValid() ? 0 : Columns; }
const AssetDetails* AssetListModel::details(int n) const {
  auto it = extra.constFind(n);
  return it == extra.cend() ? nullptr : &it.value();
}
const Cover* AssetListModel::cover(int n) const {
  if (!pixels || n < 0 || n >= rowCount()) return nullptr;
  const auto key = rows[n].identity();
  if (auto* exact = images.object(key + QString::number(pixels))) return exact;
  return images.object(key + QString::number(pixels == 256 ? 512 : 256));
}
QVariant AssetListModel::headerData(int section, Qt::Orientation axis, int role) const {
  if (axis == Qt::Horizontal && section >= 0 && section < Columns) {
    if (role == Qt::DisplayRole) return labels().at(section);
    if (role == Qt::ToolTipRole && section == Added) return tr("Creation date of the logical asset");
  }
  return {};
}
QVariant AssetListModel::data(const QModelIndex& idx, int role) const {
  if (!idx.isValid() || idx.row() >= rowCount()) return {};
  const auto& a = rows[idx.row()];
  const auto* d = details(idx.row());
  if (role == Qt::AccessibleDescriptionRole && (idx.column() == Title || idx.column() == Thumbnail)) {
    if (auto* c = cover(idx.row()); c && c->isModel()) return tr("3D model thumbnail");
  }
  if (role == Qt::ToolTipRole && idx.column() == Size) return a.bytes.isEmpty() ? a.sizeText() : tr("%1 bytes").arg(a.bytes);
  if ((role == Qt::AccessibleTextRole || role == Qt::ToolTipRole) && idx.column() == Title) {
    QString s = a.summary();
    if (a.marked && !a.note.isEmpty()) s += "\n" + tr("Attention note: %1").arg(a.note);
    if (!a.libraryName.isEmpty()) s += "\n" + tr("Library: %1").arg(a.libraryName);
    if (a.edit != AssetRow::Clean) s += "\n" + a.editText();
    if (d && !d->health.isEmpty()) s += "\n" + d->health;
    if (auto* c = cover(idx.row())) {
      if (c->isModel()) s += "\n" + tr("3D model thumbnail");
      else if (!c->reason.isEmpty()) s += "\n" + c->reason;
    }
    if (role == Qt::ToolTipRole) return plainTip(s);
    return s;
  }
  if (role != Qt::DisplayRole && role != Qt::ToolTipRole && role != Qt::AccessibleTextRole) return {};
  switch (idx.column()) {
    case Library: return a.libraryName;
    case Changes: return a.editText();
    case Title: return a.title;
    case Formats: return a.formats;
    case Files: return QLocale().toString(a.files);
    case Size: return a.sizeText();
    case Source: return a.source;
    case Added: return localTime(a.created, role == Qt::ToolTipRole);
    case Tags: if (d) return d->tags; break;
    case Category: if (d) return d->categories; break;
    case Description: if (d) return d->description; break;
    case Id: return a.id;
    case Modified: if (d) return localTime(d->modified, role == Qt::ToolTipRole); break;
  }
  return {};
}

void AssetListModel::start(const QString& root, const QString& library, const QString& key, const QString& dir,
                           const Json& structure) {
  if (libraryId != library) edits.clear();
  activeQuery = structure.is_null() ? basicQuery(key, dir) : structure;
  ++generation;
  cancelBatch();
  queryStop.request_stop();
  viewStop.request_stop();
  for (auto& request : pending) request.request_stop();
  if (models) {
    cancelModel();
    models->last = -1;
  }
  if (structure.is_null() || path != root || libraryId != library) readers->libraryEpoch = generation;
  if (readers->libraryEpoch == generation || readers->viewed != sources.handles) {
    readers->viewEpoch = generation;
    readers->modelWork.reset(++readers->modelEpoch);
    readers->viewed = sources.handles;
  }
  readers->thumbs.reset(readers->viewEpoch);
  readers->views.reset(readers->viewEpoch);
  readers->pages.reset(readers->libraryEpoch);
  readers->counts.reset(readers->libraryEpoch);
  readers->info.reset(readers->libraryEpoch);
  queryStop = {};
  beginResetModel();
  inspected.clear();
  if (filteringPictures()) dictionary = std::make_shared<Dictionary>();
  rows.clear();
  pending.clear();
  extra.clear();
  requested.clear();
  images.clear();
  count = -1;
  loading = checking = false;
  instance.clear();
  cursor.clear();
  retryCursor.clear();
  path = root;
  libraryId = library;
  sortKey = key;
  direction = dir;
  endResetModel();
  emit countChanged();
  if (root.isEmpty()) return;
  checkIndex();
  fetch();
  readers->run(
      this, readers->counts, "count", queryStop.get_token(),
      [q = activeQuery, set = sources](Session* s, std::stop_token stop) {
        if (q.value("scope", "library") == "all") {
          query::MultiQuery request;
          request.count = true;
          return take(set.run(request, q, stop)).at("count").get<qint64>();
        }
        return take(s->count(q, stop)).at("count").get<qint64>();
      },
      [this](qint64 value) {
        count = value;
        emit countChanged();
      },
      [this](QString error, bool) {
        count = -2;
        emit countChanged();
        emit failed(error);
      });
}
void AssetListModel::checkIndex() {
  if (checking || path.isEmpty()) return;
  checking = true;
  readers->run(
      this, readers->info, "info", queryStop.get_token(),
      [](Session& s, std::stop_token stop) { return take(s.info(stop)); },
      [this](const Json& info) {
        auto id =
            text(info.at("index_instance")) + ":" + QString::fromStdString(info.at("index_generation").dump());
        emit projection(info.at("formats_outdated").get<bool>());
        checking = false;
        if (!instance.isEmpty() && instance != id)
          emit stale();
        else
          instance = id;
      },
      [this](QString error, bool) {
        checking = false;
        emit failed(error);
      });
}
void AssetListModel::fetchBatch() {
  if (loading || !more()) return;
  if (!batching) {
    batchStop = {};
    batching = firstBatch = true;
  }
  fetch(true);
}

void AssetListModel::cancelBatch() {
  if (!batching) return;
  batchStop.request_stop();
  batching = loading = false;
  rows.resize(rowCount());
  staged = 0;
  stagedCursor.clear();
}

void AssetListModel::retryPage() {
  if (loading || !canRetryPage()) return;
  cursor.swap(retryCursor);
  fetch();
}

void AssetListModel::fetch(bool bulk) {
  if (path.isEmpty() || loading || (!more() && !rows.empty())) return;
  loading = true;
  readers->run(
      this, readers->pages, "page", batching ? batchStop.get_token() : queryStop.get_token(),
      [q = activeQuery, after = staged ? stagedCursor : cursor, limit = bulk ? batchPageSize : pageSize,
       pool = readers.get(), epoch = generation,
       key = sortKey, dir = direction, set = sources, reader = std::move(openingReader)](Session* s, std::stop_token stop) {
        // Keep the WAL index alive until the page worker has its own session.
        (void)reader;
        auto prepared = std::exchange(pool->firstPage, std::nullopt);
        if (epoch == 1 && q.at("where").is_null() && q.at("trash") == "exclude" && q.at("scope") == "library" &&
            prepared && pool->firstKey == key && pool->firstDir == dir)
          return std::move(*prepared);
        if (q.value("scope", "library") == "all") {
          query::MultiQuery request;
          request.limit = limit;
          request.after = after;
          return unpack(take(set.run(request, q, stop)), set);
        }
        return unpack(take(s->page(q, limit, after, stop, true)));
      },
      [this](Page page) {
        const int first = rowCount();
        loading = false;
        // End and Select All publish the first page immediately, then roughly
        // double the visible prefix. The unpublished tail lives in the same list.
        if (batching && !firstBatch && !page.cursor.empty() && !page.rows.isEmpty() &&
            rows.size() + page.rows.size() < 2LL * first) {
          stagedCursor = std::move(page.cursor);
          staged += static_cast<int>(page.rows.size());
          rows.append(std::move(page.rows));
          fetchBatch();
          emit countChanged();
          return;
        }
        firstBatch = false;
        retryCursor.clear();
        cursor = std::move(page.cursor);
        stagedCursor.clear();
        if (cursor.empty()) batching = false;
        if (staged || !page.rows.isEmpty()) {
          beginInsertRows({}, first, loaded() + static_cast<int>(page.rows.size()) - 1);
          rows.append(std::move(page.rows));
          staged = 0;
          if (!edits.isEmpty())
            for (int i = first; i < rowCount(); ++i)
              if (rows.at(i).library == libraryId) rows[i].edit = edits.value(rows.at(i).id);
          endInsertRows();
        }
        emit inserted(first);
      },
      [this](QString error, bool invalid) {
        cancelBatch();
        loading = false;
        if (invalid)
          emit stale();
        else {
          // cancelBatch dropped the unpublished tail. Only a viewer can explicitly retry.
          retryCursor = std::exchange(cursor, {});
          emit failed(error);
        }
      });
}

void AssetListModel::invalidateFiles(const QString& library, const QString& asset) {
  for (int n = 0; n < rowCount(); ++n) {
    const auto& item = rows[n];
    if (item.library != library || item.id != asset) continue;
    if (pending.contains(n)) pending.take(n).request_stop();
    if (models && models->active == n) cancelModel();
    for (int edge : {pixels, 256, 512}) images.remove(item.identity() + QString::number(edge));
    extra.remove(n);
    requested.remove(n);
    emit dataChanged(index(n, 0), index(n, Columns - 1));
    break;
  }
}

void AssetListModel::configurePictures(std::vector<std::string> tags, bool force) {
  if (!force && sensitiveTags == tags) return;
  sensitiveTags = std::move(tags);
  dictionary = filteringPictures() ? std::make_shared<Dictionary>() : nullptr;
  viewStop.request_stop();
  extra.clear();
  requested.clear();
  emit picturesReset();
  emit picturesChanged();
}

PictureState AssetListModel::pictureState(int n) const {
  if (!filteringPictures()) return PictureState::clear;
  const auto* d = details(n);
  if (!d) return PictureState::pending;
  if (!d->known) return PictureState::unavailable;
  const auto matches = [&](const TagKeys& keys) {
    return std::ranges::any_of(keys, [&](const auto& key) { return d->sensitive->contains(key); });
  };
  if (matches(d->confirmed)) return PictureState::hidden;
  const auto& a = rows.at(n);
  if (a.library == libraryId) {
    if (draftState != PictureState::clear) return draftState;
    if (a.edit != AssetRow::Clean && draftTags && matches(draftTags(a.id))) return PictureState::hidden;
  }
  return PictureState::clear;
}

void AssetListModel::visible(int first, int last, int edge, bool tags, int current, int tipRow) {
  const int end = edge ? std::min(rowCount() - 1, last + (last - first + 1)) : -1;
  for (auto it = pending.begin(); it != pending.end();) {
    if (pixels == edge && it.key() >= first && it.key() <= end) { ++it; continue; }
    it->request_stop();
    ++cancellations;
    it = pending.erase(it);
  }
  readers->thumbs.prune();
  if (models) {
    if (pixels != edge || !edge || models->active < first || models->active > last) cancelModel();
    for (int i = first; edge && i <= last; ++i) {
      if (pixels == edge && i >= models->first && i <= models->last) continue;
      const auto key = rows[i].identity() + QString::number(edge);
      if (auto* c = images.object(key); c && c->kind == Cover::Retry) images.remove(key);
    }
    models->first = first;
    models->last = edge ? last : -1;
  }
  pixels = edge;
  for (int n = first; n <= end; ++n) {
    if (pending.contains(n) || images.contains(rows[n].identity() + QString::number(edge))) continue;
    ++requests;
    auto token = pending[n].get_token();
    auto id = rows[n].id;
    auto finish = [this, n](const Cover& result) {
      pending.remove(n);
      publishCover(n, result);
      nextModel();
    };
    readers->run(this, readers->thumbs, "thumbnail", token,
      [id, edge, safe = readers->safe](Session& s, std::stop_token stop) {
        auto result = take(s.gui_thumbnail(id.toStdString(), edge, stop));
        if (result.reason.empty()) return asCover(result, Cover::Image);
        Cover missing{{}, reason(result.reason)};
        if (result.has_projects) {
          missing.kind = Cover::PendingProject;
          missing.manifest = std::move(result.manifest_sha256);
          return missing;
        }
#ifdef AM_WITH_RENDER3D
        if (!safe && (result.reason == "no_image" || result.reason == "unsupported" ||
                      result.reason == "too_large" || result.reason == "decode_failed")) {
          missing.kind = Cover::PendingModel;
          missing.manifest = std::move(result.manifest_sha256);
        }
#else
        (void)safe;
#endif
        return missing;
      }, finish, [finish](QString error, bool) { finish(Cover{{}, error, false, Cover::Retry}); }, rows[n].library);
  }
  nextModel();
  QSet<int> needed;
  if (filteringPictures()) needed = inspected;
  if (tags || (edge && filteringPictures())) for (int n = first; n <= last; ++n) needed.insert(n);
  if (current >= 0 && current < rowCount()) needed.insert(current);
  if (tipRow >= first && tipRow <= last && tipRow >= 0) needed.insert(tipRow);
  if (needed == requested) return;
  requested = needed;
  viewStop.request_stop();
  readers->views.prune();
  viewStop = {};
  extra.removeIf([&](auto it) { return !needed.contains(it.key()); });
  std::map<QString, QList<int>> groups;
  for (int n : needed) if (!extra.contains(n)) groups[rows[n].library].append(n);
  for (const auto& [source, missing] : groups)
  for (qsizetype start = 0; start < missing.size(); start += 500) {
    const auto batch = missing.mid(start, 500);
    std::vector<std::string> ids;
    for (int n : batch) ids.push_back(rows[n].id.toStdString());
    readers->run(this, readers->views, "view", viewStop.get_token(),
      [ids, source, cache = dictionary, names = sensitiveTags](Session& s, std::stop_token stop) {
        std::shared_ptr<const TagKeys> keys;
        if (cache) {
          auto& saved = (*cache)[source];
          if (!saved) saved = std::make_shared<TagKeys>(take(s.tag_keys(names, stop)));
          keys = saved;
        }
        const auto doc = take(s.view(ids, stop));
        QList<AssetDetails> result;
        for (const auto& r : doc.at("rows")) result.append(unpackDetails(r, keys));
        return result;
      }, [this, batch](const QList<AssetDetails>& result) {
        for (qsizetype i = 0; i < batch.size(); ++i) {
          extra.insert(batch[i], result[i]);
          emit dataChanged(index(batch[i], Title), index(batch[i], filteringPictures() ? Thumbnail : Modified));
        }
        if (filteringPictures()) emit picturesChanged();
        emit detailsReady();
      }, [this, batch](QString error, bool) {
        if (filteringPictures()) {
          for (int n : batch) extra.insert(n, AssetDetails{});
          emit picturesChanged();
        }
        emit failed(error);
      }, source);
  }
}

void AssetListModel::publishCover(int n, const Cover& result) {
  const auto key = rows[n].identity() + QString::number(pixels);
  images.insert(key, new CachedCover(result, imageBytes), 1 + result.image.sizeInBytes() / 1024);
  if (result.kind == Cover::PendingModel || result.kind == Cover::PendingProject) return;
  emit dataChanged(index(n, Title), index(n, Title),
                   {Qt::DecorationRole, Qt::ToolTipRole, Qt::AccessibleTextRole, Qt::AccessibleDescriptionRole});
  emit dataChanged(index(n, Thumbnail), index(n, Thumbnail), {Qt::DecorationRole, Qt::AccessibleDescriptionRole});
  emit coverReady(n);
}

void AssetListModel::cancelModel() {
  if (!models || models->active < 0) return;
  models->stop.request_stop();
  models->active = -1;
  readers->modelWork.prune();
  // A submitted frame still owns a mesh. Its completion releases the draw slot.
}

void AssetListModel::prioritizeView(const QObject* view, bool active) {
  if (!models) return;
  if (active) {
    models->foreground.insert(view);
    cancelModel();
  } else if (models->foreground.remove(view)) {
    QTimer::singleShot(0, this, &AssetListModel::nextModel);
  }
}

void AssetListModel::modelCacheWritable(bool writable) {
  if (!models || readers->modelDisk == writable) return;
  cancelModel();
  readers->modelDisk = writable;
  readers->modelWork.reset(++readers->modelEpoch);
  nextModel();
}

void AssetListModel::finishModel(const Cover& result) {
  const int n = std::exchange(models->active, -1);
  publishCover(n, result);
  nextModel();
}

void AssetListModel::nextModel() {
  if (!models || models->active >= 0 || models->drawing || !models->foreground.isEmpty()) return;
  int n = -1;
  for (int i = models->first; i <= models->last; ++i) {
    if (pending.contains(i)) return;  // Visible pictures take priority.
    if (n != -1) continue;
    const auto* c = images.object(rows[i].identity() + QString::number(pixels));
    if (c && (c->kind == Cover::PendingModel || c->kind == Cover::PendingProject)) n = i;
  }
  if (n < 0) return;
  const auto* candidate = cover(n);
  const auto& item = rows[n];
  models->active = n;
  models->stop = {};
  const auto token = models->stop.get_token();
  auto retry = [this](const QString& error, bool) { finishModel({{}, error, false, Cover::Retry}); };
#ifdef AM_PROJECT_PICTURES
  if (candidate->kind == Cover::PendingProject) {
    readers->run(this, readers->modelWork, "projectPicture", token,
      [id = item.id.toStdString(), manifest = candidate->manifest, edge = pixels,
       cache = projectCache](Session& session, std::stop_token stop) {
        return take(session.project_picture({session.library_id(),id},{},manifest,edge,*cache,stop));
      }, [this, original = *candidate](const auto& picture) {
        auto missing = original;
        if (picture.reason.empty()) return finishModel(asCover(picture,Cover::Image));
        missing.kind = Cover::Image;
#ifdef AM_WITH_RENDER3D
        if (!readers->safe) missing.kind = Cover::PendingModel;
#endif
        finishModel(missing);
      }, retry, item.library);
    return;
  }
#endif
#ifdef AM_WITH_RENDER3D
  readers->run(this, readers->modelWork, "modelSource", token,
    [id = item.id.toStdString(), manifest = candidate->manifest, edge = pixels](Session& s, std::stop_token stop) {
      return take(s.model_thumbnail(id, manifest, edge, stop));
    },
    [this, token, missing = candidate->reason, library = item.library, retry](auto selected) {
      if (!selected) return finishModel({{}, missing});
      if (selected->cached.cache_hit) return finishModel(asCover(selected->cached, Cover::Model));
      if (models->unavailable || (!thumbnailRenderer && model::initializationFailed()))
        return finishModel({{}, missing});
      auto source = std::make_shared<am::application::ModelThumbnail>(std::move(*selected));
      const auto id = library + "/" + QString::fromStdString(source->file.id + "/" + source->file.sha256);
      const auto refused = [this, id](const QString& why) {
        models->refusals.insert(id, why);
        finishModel({{}, why, false, Cover::ModelIssue});
      };
      if (models->refusals.contains(id))
        return finishModel({{}, models->refusals.value(id), false, Cover::ModelIssue});
      const auto& length = source->file.size_bytes;
      std::uint64_t bytes = 0;
      const auto end = length.data() + length.size();
      const auto size = std::from_chars(length.data(), end, bytes);
      if (size.ec != std::errc{} || size.ptr != end || bytes > thumbnailLimits.source_bytes)
        return refused(tr("Model too large for an automatic thumbnail"));
      struct ReadResult { model::Scene mesh; am::Error error; };
      readers->run(this, readers->modelWork, "modelMesh", token,
        [source, limits = thumbnailLimits](Session& s, std::stop_token stop) -> ReadResult {
          auto result = s.model_file(source->ref, source->file.id, stop, {}, source->file.sha256,
                                     source->manifest_sha256, limits);
          if (!result) return {{}, result.error()};
          return {std::make_shared<am::geometry::Mesh>(std::move(*result)), {}};
        },
        [this, source, refused, retry](ReadResult read) {
          if (read.mesh) return renderModel(source, std::move(read.mesh));
          const auto& message = read.error.message_id;
          if (message == "am.model.invalid_stl" || message == "am.model.invalid_ply" ||
              message == "am.model.invalid_obj")
            return refused(tr("Invalid model"));
          if (message == "am.model.no_surface" || message == "am.model.unsupported_faces" ||
              message == "am.model.obj_unsupported_faces" || message == "am.model.invalid_3mf" ||
              message == "am.model.no_model_3mf" || message == "am.model.required_extension_3mf")
            return refused(guiMessage(read.error));
          // Allocation failures share the message but may succeed on a later visit.
          if (read.error.message_id == "am.model.too_large" && read.error.ctx.operation == "model.limit")
            return refused(tr("Model too large for an automatic thumbnail"));
          retry(guiMessage(read.error), false);
        }, retry, library);
    }, retry, item.library);
#else
  (void)token;
  (void)retry;
#endif
}

#ifdef AM_WITH_RENDER3D
void AssetListModel::renderModel(std::shared_ptr<const am::application::ModelThumbnail> source, model::Scene mesh) {
  auto& backend = thumbnailRenderer ? *thumbnailRenderer : model::renderer();
  const auto token = models->stop.get_token();
  models->drawing = true;
  const auto edge = source->edge;
  backend.draw({std::move(mesh), am::geometry::preset(am::geometry::View::isometric), {edge, edge}, 1,
                {}, token, model::axisFromCode(source->file.axis.effective), true},
    [this, guard = QPointer<AssetListModel>(this), source, token](model::Frame frame) {
      if (!guard) return;
      models->drawing = false;
      if (frame.error == model::Failure::unavailable) models->unavailable = true;
      if (token.stop_requested()) return nextModel();
      if (models->unavailable || (!thumbnailRenderer && model::initializationFailed()))
        return finishModel({{}, tr("No image")});
      if (frame.image.isNull() || frame.error != model::Failure::none)
        return finishModel({{}, tr("Could not draw the 3D model."), false, Cover::Retry});
      readers->run(this, readers->modelWork, "modelStore", token,
        [source, image = std::move(frame.image)](Session& s, std::stop_token stop) {
          const auto rgba = image.convertToFormat(QImage::Format_RGBA8888);
          am::image::Raster raster{rgba.width(), rgba.height(), {}};
          const auto stride = std::size_t(raster.width) * 4;
          raster.rgba.resize(stride * raster.height);
          for (int y = 0; y < raster.height; ++y)
            std::memcpy(raster.rgba.data() + y * stride, rgba.constScanLine(y), stride);
          return asCover(take(s.store_model_thumbnail(*source, raster, stop)), Cover::Model);
        }, [this](const Cover& result) { finishModel(result); },
        [this](QString error, bool) { finishModel({{}, error, false, Cover::Retry}); },
        QString::fromStdString(source->ref.library_id));
    });
}
#endif
