#pragma once
#include "connections.hpp"
#include <QAbstractTableModel>
#include <optional>
#include <set>
#include <nlohmann/json.hpp>
#include <QCache>
#include <QImage>
#include <QSet>
#include <functional>
#include <memory>
#include <stop_token>
#include <string>
#ifdef AM_WITH_RENDER3D
#include "model_renderer.hpp"
namespace am::application { struct ModelThumbnail; }
#include "am/processing/geometry/stl.hpp"
#endif

namespace am::application { class ProjectCache; }
struct WindowOptions;

QString dataSizeText(double bytes, std::optional<quint64> done = {});
// Names come from archives and tags: a tooltip must not read them as markup.
QString plainTip(const QString& text);

struct AssetRow {
  QString library, id, title, formats, source, bytes, created, health;
  qint64 files = 0;
  bool incomplete = false, suggestions = false, trashed = false;
  enum Edit { Clean, Dirty, Writing, Waiting, Failed } edit = Clean;
  QString libraryName, root;
  bool marked = false;
  QString note;
  QString identity() const { return library + "/" + id; }
  QString editText() const;
  static QString healthLabel(const QString& health);
  QStringList statuses() const;
  QString sizeText() const;
  QString summary() const;
};

enum class PictureState { clear, pending, hidden, unavailable };
using TagKeys = std::set<std::string>;

struct AssetDetails {
  std::shared_ptr<const TagKeys> sensitive;
  TagKeys confirmed;
  bool known = false;
  QString tags, categories, description, modified, health;
  QStringList paths;
};

struct Cover {
  QImage image;
  QString reason;
  bool hit = false;
  enum Kind { Image, PendingProject, PendingModel, Model, ModelIssue, Retry } kind = Image;
  std::string manifest{};
  bool isModel() const { return kind == Model && !image.isNull(); }
};

class AssetListModel final : public QAbstractTableModel {
  Q_OBJECT
public:
  enum Column { Title, Formats, Files, Size, Source, Added, Tags, Category, Description, Id, Modified, Thumbnail, Changes, Library, Columns };
  explicit AssetListModel(bool safe, QObject* parent);
  ~AssetListModel() override;
  static std::unique_ptr<AssetListModel> prepare(const WindowOptions&);
  std::optional<Settings> initialSettings;
  std::optional<Snapshot> initialSnapshot;
  std::shared_ptr<am::library::Library> openingReader;
  QString initialPath, expectedId;
  void cancelStartup() { if (!generation) queryStop.request_stop(); }
  int rowCount(const QModelIndex& parent = {}) const override;
  int columnCount(const QModelIndex& parent = {}) const override;
  QVariant headerData(int section, Qt::Orientation, int role) const override;
  QVariant data(const QModelIndex&, int role) const override;
  const AssetRow& row(int n) const { return rows.at(n); }
  const AssetDetails* details(int n) const;
  const Cover* cover(int n) const;
  void start(const QString& root, const QString& library, const QString& key, const QString& dir,
             const nlohmann::json& structure = nullptr);
  LibrarySet sources;
  void fetch(bool bulk = false);
  void fetchBatch();
  bool canRetryPage() const { return !retryCursor.empty(); }
  void retryPage();
  void cancelBatch();
  int loaded() const { return static_cast<int>(rows.size()); }
  bool filteringPictures() const { return !sensitiveTags.empty(); }
  PictureState pictureState(int row) const;
  void configurePictures(std::vector<std::string> tags, bool force = false);
  void refreshPictures() { if (filteringPictures()) configurePictures(sensitiveTags, true); }
  QSet<int> inspected;
  PictureState draftState = PictureState::clear;
  std::function<const TagKeys&(const QString&)> draftTags;
  void checkIndex();
  void invalidateFiles(const QString& library, const QString& asset);
  std::shared_ptr<am::application::ProjectCache> projectCache;
  void prioritizeView(const QObject* view, bool active);
  void modelCacheWritable(bool writable);
  void setEdit(const QString&, AssetRow::Edit);
  void visible(int first, int last, int edge, bool tags, int current, int tipRow = -1);
  bool more() const { return !cursor.empty(); }
  bool busy() const { return loading; }
  qint64 total() const { return count; }
  quint64 epoch() const { return generation; }
  qint64 cachedImageBytes() const { return imageBytes; }
  int requests = 0, cancellations = 0;
  int batchPageSize = 1000;  // Traversal hypothesis, bounded by the service page limit.
  int pageSize = 100;  // Interactive page size hypothesis.
  // Optional instrumentation for delayed reads in offscreen tests.
  std::function<void(QString, std::stop_token)> beforeRead;
  std::function<void(QString)> beforeOpen;
signals:
  void startupChanged();
  void inserted(int first);
  void countChanged();
  void stale();
  void projection(bool outdated);
  void failed(QString message);
  void picturesChanged();
  void picturesReset();
  void detailsReady();
  void coverReady(int row);
private:
  friend class GuiTest;
  void publishCover(int n, const Cover&);
  struct Models;
  std::unique_ptr<Models> models;
  void nextModel();
  void cancelModel();
  void finishModel(const Cover&);
#ifdef AM_WITH_RENDER3D
  void renderModel(std::shared_ptr<const am::application::ModelThumbnail>, model::Scene);
  model::Renderer* thumbnailRenderer = nullptr;
  // Hypotheses for automatic reads only, independent of the interactive view.
  am::geometry::ModelLimits thumbnailLimits{512ULL << 20, 128ULL << 20, 128ULL << 20};
#endif
  struct Readers;
  std::unique_ptr<Readers> readers;
  QList<AssetRow> rows;
  QHash<QString, AssetRow::Edit> edits;
  QString path, libraryId, sortKey, direction, instance;
  // cursor always resumes immediately after the last published row.
  std::string cursor, stagedCursor, retryCursor;
  int staged = 0;
  bool batching = false, firstBatch = false;
  std::stop_source batchStop;
  nlohmann::json activeQuery;
  quint64 generation = 0;
  qint64 count = -1;
  bool loading = false, checking = false;
  int pixels = 0;
  struct CachedCover : Cover {
    qint64& bytes;
    CachedCover(const Cover& cover, qint64& total) : Cover(cover), bytes(total) { bytes += image.sizeInBytes(); }
    ~CachedCover() { bytes -= image.sizeInBytes(); }
  };
  qint64 imageBytes = 0;
  QCache<QString, CachedCover> images;
  QHash<int, std::stop_source> pending;
  // Only the serial views worker touches the contents of a given snapshot.
  using Dictionary = std::map<QString, std::shared_ptr<const TagKeys>>;
  std::shared_ptr<Dictionary> dictionary;
  std::vector<std::string> sensitiveTags;
  QHash<int, AssetDetails> extra;
  QSet<int> requested;
  std::stop_source queryStop, viewStop;
};
