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
class QToolButton;
class QComboBox;
class MainWindow;
class Search;
class Inspector;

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
  void capture(app::Workspace&) const;
  bool restore(const app::Workspace&, bool strict = false);
  void setTable(bool show);
  bool isTable() const;
  int selectionCount() const;
  void copyIds();
  void columns(QPoint at);
  static QColor frameColor(const QPalette& palette);
  int thumbnailSize() const { return edge; }
  const QString& sortKey() const { return key; }
  Qt::SortOrder sortOrder() const { return dir == "asc" ? Qt::AscendingOrder : Qt::DescendingOrder; }
  void setSize(int size);
  void updatePresets();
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
protected:
  bool eventFilter(QObject*, QEvent*) override;
private:
  friend class Inspector;
  friend class Search;
  enum Operation { Idle, End, SelectAll, Restore };
  MainWindow* window;
  QStackedWidget* stack;
  QComboBox* sizes;
  QToolButton* toggle;
  QLabel* empty;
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
  int removed = 0;
  QAbstractItemView* view() const;
  void resizeCards();
  void updateVisible();
  void updateDetails();
  void updateStatus();
  void page(int first);
  void menu(QAbstractItemView*, QPoint);
  void showCurrent();
};
