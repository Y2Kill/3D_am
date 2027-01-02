#pragma once
#include "asset_model.hpp"
#include "session.hpp"
#include <QWidget>
#include <QTimer>

class QListView;
class QTableView;
class QAbstractItemView;
class QItemSelectionModel;
class QStackedWidget;
class QLabel;
class QPushButton;
class QToolButton;
class MainWindow;
class Search;
class Inspector;

// Coordinates are local to the viewport, in logical pixels.
struct CardLayout {
  enum Part { None, Health, Incomplete, Changes, Suggestions, Attention, Trash, Info, Title, Format, Count, Size };
  struct Badge {
    Part part;
    QRect box;
    QString text;
  };
  QRect card, preview, info, title, count, size, tags;
  QFont caption, bold, small;
  QString countText;
  QList<Badge> badges;
  CardLayout(const QRect& cell, const QFont& font, const AssetRow& row,
             const app::CardFields& fields, int edge, bool showTags);
  struct Hit { Part part = None; QRect box; };
  Hit hit(QPoint point) const;
  QString tooltip(Part part, const AssetRow& row, const AssetDetails* details) const;
  QString titleText(const AssetRow& row) const;
};

// Only the final paint path sees this reduced raster.
enum class PicturePlace { card, table, editor, preview, viewer, separate, model };
extern std::function<void(PicturePlace, const QImage&, const QImage&)> observePicture;
QImage pictureForPaint(const QImage& image, bool obscure, PicturePlace place);

class Catalog final : public QWidget {
  Q_OBJECT
public:
  Catalog(MainWindow* owner, AssetListModel* initialModel);
  void bind();
  struct PaintSample {
    int row;
    qint64 lookup, preview, beforeTitle, elide, drawTitle, total;
    bool image;
  };
  // Optional observer for the first paint in the window benchmark.
  std::function<void(PaintSample)> observePaint;
  void open(const QString& path, const QString& id);
  void reload();
  void revealCreated(QString id);
  quint64 selectionVersion = 0;
  QString seeking;
  QStringList postponed;
  void refreshFiles(const QString& asset, const QString& changed);
  void capture(app::Workspace&) const;
  bool restore(const app::Workspace&, bool strict = false);
  void setTable(bool show);
  bool isTable() const;
  int selectionCount() const;
  QString selectedAsset() const;
  bool foreignSelection() const;
  void copyIds();
  void selectIds(const QSet<QString>&, bool trash, bool preserveQuery = false);
  void columns(QPoint at);
  static QColor frameColor(const QPalette& palette);
  int thumbnailSize() const { return edge; }
  const QString& sortKey() const { return key; }
  Qt::SortOrder sortOrder() const { return dir == "asc" ? Qt::AscendingOrder : Qt::DescendingOrder; }
  void setSize(int size);
  void updatePresets();
  void applySensitive();
  const app::CardFields& cardFields() const { return fields; }
  void setCardFields(app::CardFields value);
  static QPixmap sampleCard(const QWidget& widget, int edge, app::CardFields fields, bool tags);
  static QStringList heightLabels();
  void setRowHeight(int height);
  int rowHeight() const { return heightChoice; }
  void showThumbnails(bool show);
  void setSort(int column, Qt::SortOrder order);
  void showTags(bool show);
  bool tagsVisible() const { return tags; }
  void sortBy(int col);
  void selectEverything();
  void goToEnd();
  void cancel();
  bool traversing() const;
  QPair<int,int> visibleRange() const;
  Search* searchBar;
  AssetListModel* model;
  QListView* cards;
  QTableView* table;
  QItemSelectionModel* selection;
  Inspector* inspector = nullptr;
  QLabel* details = nullptr;
  void chooseSize(int i);
  QLabel* status;
signals:
  void changed();
  void traversalDone();
  void hiddenAsset(QString id);
protected:
  bool eventFilter(QObject*, QEvent*) override;
private:
  friend class Inspector;
  friend class Search;
  enum Operation { Idle, End, SelectAll, Restore };
  MainWindow* window;
  QStackedWidget* stack;
  QLabel* empty;
  QWidget* emptyPage;
  QPushButton *clearFilters, *importButton;
  QTimer viewportTimer;
  QString root, library, key = "added", dir = "desc";
  QByteArray defaultHeader;
  app::CardFields fields;
  int edge = app::default_thumbnail_sizes[1];
  int heightChoice = app::table_heights.front();
  bool tags = false;
  Operation job = Idle;
  QSet<QString> remaining;
  QString currentId;
  int reviewRow = -1;
  qint64 reviewTotal = -1;
  QString nextReviewId;
  QString firstPageSelection;
  QPersistentModelIndex pendingScroll;
  bool applyingRestore = false;
  int removed = 0;
  QAbstractItemView* view() const;
  void resizeCards();
  void updateVisible();
  QPersistentModelIndex tipIndex;
  QString pendingTip;
  CardLayout cardLayout(const QModelIndex&) const;
  void showCardTip(QPoint point, QPoint global);
  void updateDetails();
  void updateStatus();
  void showEmpty(const QString& text, bool filtered);
  void page(int first);
  void menu(QAbstractItemView*, QPoint);
  void showCurrent();
};
