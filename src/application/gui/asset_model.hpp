#pragma once
#include <QAbstractTableModel>
#include <QCache>
#include <QImage>
#include <QSet>
#include <functional>
#include <memory>
#include <stop_token>

struct AssetRow {
  QString library, id, title, formats, source, bytes, created, health;
  qint64 files = 0;
  bool incomplete = false, suggestions = false, trashed = false;
  QStringList statuses() const;
  QString sizeText() const;
  QString summary() const;
};

struct AssetDetails {
  QString tags, categories, description, modified, health;
};

struct Cover {
  QImage image;
  QString reason;
  bool hit = false;
};

class AssetListModel final : public QAbstractTableModel {
  Q_OBJECT
public:
  enum Column { Title, Formats, Files, Size, Source, Added, Tags, Category, Description, Id, Modified, Columns };
  explicit AssetListModel(bool safe, QObject* parent);
  ~AssetListModel() override;
  int rowCount(const QModelIndex& parent = {}) const override;
  int columnCount(const QModelIndex& parent = {}) const override;
  QVariant headerData(int section, Qt::Orientation, int role) const override;
  QVariant data(const QModelIndex&, int role) const override;
  const AssetRow& row(int n) const { return rows.at(n); }
  const AssetDetails* details(int n) const;
  const Cover* cover(int n) const;
  void start(const QString& root, const QString& library, const QString& key, const QString& dir);
  void fetch(bool bulk = false);
  void checkIndex();
  void visible(int first, int last, int edge, bool tags, int current);
  bool more() const { return !cursor.empty(); }
  bool busy() const { return loading; }
  qint64 total() const { return count; }
  quint64 epoch() const { return generation; }
  int requests = 0, cancellations = 0;
  int pageSize = 100;  // Interactive page size hypothesis.
  // Optional instrumentation for delayed reads in offscreen tests.
  std::function<void(QString, std::stop_token)> beforeRead;
signals:
  void inserted(int first);
  void countChanged();
  void stale();
  void failed(QString message);
  void detailsReady();
  void coverReady(int row);
private:
  friend class GuiTest;
  struct Readers;
  std::unique_ptr<Readers> readers;
  QList<AssetRow> rows;
  QString path, libraryId, sortKey, direction, instance;
  std::string cursor;
  quint64 generation = 0;
  qint64 count = -1;
  bool loading = false, checking = false;
  int pixels = 0;
  QCache<QString, Cover> images;
  QHash<int, std::stop_source> pending;
  QHash<int, AssetDetails> extra;
  QSet<int> requested;
  std::stop_source queryStop, viewStop;
};
