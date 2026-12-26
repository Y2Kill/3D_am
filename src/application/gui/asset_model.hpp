#pragma once
#include "connections.hpp"
#include <QAbstractTableModel>
#include <optional>
#include <nlohmann/json.hpp>
#include <QCache>
#include <QImage>
#include <QSet>
#include <functional>
#include <memory>
#include <stop_token>

struct WindowOptions;

struct AssetRow {
  QString library, id, title, formats, source, bytes, created, health;
  qint64 files = 0;
  bool incomplete = false, suggestions = false, trashed = false;
  enum Edit { Clean, Dirty, Writing, Waiting, Failed } edit = Clean;
  QString libraryName, root;
  QString identity() const { return library + "/" + id; }
  QString editText() const;
  static QString healthLabel(const QString& health);
  QStringList statuses() const;
  QString sizeText() const;
  QString summary() const;
};

struct AssetDetails {
  QString tags, categories, description, modified, health;
  QStringList paths;
};

struct Cover {
  QImage image;
  QString reason;
  bool hit = false;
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
  void checkIndex();
  void setEdit(const QString&, AssetRow::Edit);
  void visible(int first, int last, int edge, bool tags, int current, int tipRow = -1);
  bool more() const { return !cursor.empty(); }
  bool busy() const { return loading; }
  qint64 total() const { return count; }
  quint64 epoch() const { return generation; }
  qint64 cachedImageBytes() const { return imageBytes; }
  int requests = 0, cancellations = 0;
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
  void detailsReady();
  void coverReady(int row);
private:
  friend class GuiTest;
  struct Readers;
  std::unique_ptr<Readers> readers;
  QList<AssetRow> rows;
  QHash<QString, AssetRow::Edit> edits;
  QString path, libraryId, sortKey, direction, instance;
  std::string cursor;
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
  QHash<int, AssetDetails> extra;
  QSet<int> requested;
  std::stop_source queryStop, viewStop;
};
