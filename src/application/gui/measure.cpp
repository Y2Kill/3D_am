#include "catalog.hpp"
#include "window.hpp"
#include <QApplication>
#include <QElapsedTimer>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QListView>
#include <QScrollBar>
#include <QTableView>
#include <chrono>
#include <iostream>
#ifdef Q_OS_WIN
#include <windows.h>
#include <psapi.h>
#else
#include <sys/resource.h>
#endif

namespace {
qint64 peak() {
#ifdef Q_OS_WIN
  PROCESS_MEMORY_COUNTERS counters{};
  return GetProcessMemoryInfo(GetCurrentProcess(), &counters, sizeof(counters))
      ? static_cast<qint64>(counters.PeakWorkingSetSize) : -1;
#else
  rusage usage{};
  return getrusage(RUSAGE_SELF, &usage) == 0 ? usage.ru_maxrss * 1024 : -1;
#endif
}

class Scenario final : public QObject {
  enum Stage { First, Small, Large, Scroll, End, Sort, Table, Cards, Reload, All, Finished };
  Stage stage = First;
  QElapsedTimer& clock;
  Catalog* catalog;
  AssetListModel* model;
  double start = 0, previous = 0;
  QJsonArray frames, pages;
  QJsonObject result, startup;
  QString selected;
  int boundary = 0;
  QTimer motion;
  double now() const { return static_cast<double>(clock.nsecsElapsed()) / 1e6; }
  void finish(QString error = {}) {
    if (stage == Finished) return;
    motion.stop();
    stage = Finished;
    result["page_ms"] = pages;
    result["frame_ms"] = frames;
    result["peak_bytes"] = peak();
    result["assets"] = model->total();
    result["platform"] = QApplication::platformName();
    result["dpr"] = catalog->devicePixelRatioF();
    result["elapsed_ms"] = now();
    if (!error.isEmpty()) result["error"] = error;
    std::cout << QJsonDocument(result).toJson(QJsonDocument::Compact).constData() << std::endl;
    qApp->exit(error.isEmpty() ? 0 : 1);
  }
  void step() {
    // Advance one visible range at a time. At a page boundary wait for a
    // real insert and paint of its first row before continuing.
    const auto [first, last] = catalog->visibleRange();
    if (last < first) return;
    const int next = std::min({boundary, last + 1, model->rowCount() - 1});
    catalog->cards->scrollTo(model->index(next, 0), QAbstractItemView::PositionAtTop);
    if (last == model->rowCount()-1 && !model->more() && !model->busy()) endScroll();
  }
  void endScroll() {
    motion.stop();
    stage = End;
    start = now();
    catalog->goToEnd();
    catalog->cards->viewport()->update();
  }
  void painted(Stage captured, int rows, bool ready, int visible, int images, int hits, int last) {
    if (stage != captured || !rows) return;
    const double at = now();
    switch (stage) {
      case First: {
        result["main_to_first_ms"] = at;
        result["startup_offsets_ms"] = startup;
        const auto time = std::chrono::system_clock::now().time_since_epoch();
        result["first_epoch_us"] = std::chrono::duration_cast<std::chrono::microseconds>(time).count();
        stage = Small;
        catalog->cards->viewport()->update();
        break;
      }
      case Small:
      case Large: {
        if (!ready) return;
        const bool small = stage == Small;
        result[small ? "small" : "large"] = QJsonObject{{"fill_ms", at-start}, {"visible",visible},
                                                       {"images",images}, {"hits",hits}};
        start = at;
        if (small) {
          stage = Large;
          catalog->setSize(288);
        } else {
          stage = Scroll;
          boundary = model->pageSize;
          previous = at;
          motion.start();
        }
        break;
      }
      case Scroll:
        frames.append(at - previous);
        previous = at;
        if (last >= boundary) {
          pages.append(at-start);
          start = at;
          boundary += model->pageSize;
          if (pages.size() == 50) endScroll();
        }
        break;
      case End:
        if (catalog->traversing() || last != rows-1) break;
        result["end_ms"] = at-start;
        result["end_peak_bytes"] = peak();
        result["end_rows"] = rows;
        catalog->selection->clear();
        stage = Sort;
        start = now();
        catalog->setSort(AssetListModel::Title, Qt::AscendingOrder);
        break;
      case Sort:
        result["sort_ms"] = at-start;
        selected = model->row(0).id;
        catalog->selection->setCurrentIndex(model->index(0,0), QItemSelectionModel::ClearAndSelect);
        stage = Table;
        start = now();
        catalog->setTable(true);
        break;
      case Table:
      case Cards:
        if (catalog->selectionCount() != 1 || catalog->selection->currentIndex().row() != 0 ||
            model->row(0).id != selected) return finish("Lost selection");
        result[stage == Table ? "to_table_ms" : "to_cards_ms"] = at-start;
        if (stage == Table) {
          stage = Cards;
          start = now();
          catalog->setTable(false);
        } else {
          stage = Reload;
          catalog->selection->clear();
          catalog->setSort(AssetListModel::Added, Qt::DescendingOrder);
        }
        break;
      case Reload:
        stage = All;
        start = now();
        catalog->selectEverything();
        catalog->cards->viewport()->update();
        break;
      case All:
        if (catalog->traversing()) break;
        if (catalog->selectionCount() != rows || model->more()) return finish("Incomplete selection");
        result["select_all_ms"] = at-start;
        finish();
        break;
      case Finished: break;
    }
  }
  bool eventFilter(QObject* source, QEvent* event) override {
    if (event->type() != QEvent::Paint || stage == Finished ||
        source != (stage == Table ? catalog->table->viewport() : catalog->cards->viewport())) return false;
    if (stage == First && model->rowCount() && !startup.contains("paint_begin"))
      startup["paint_begin"] = now();
    auto [first, last] = catalog->visibleRange();
    int images = 0, hits = 0;
    bool ready = last >= first;
    if (stage == Small || stage == Large) {
      for (int i = first; i <= last; ++i) {
        const auto* cover = model->cover(i);
        if (!cover) { ready = false; break; }
        if (!cover->image.isNull()) ++images;
        if (cover->hit) ++hits;
      }
    }
    // Queue the timestamp after the viewport's paint handler returns.
    QTimer::singleShot(0, this, [=, this, captured = stage, rows = model->rowCount()] {
      painted(captured, rows, ready, last-first+1, images, hits, last);
    });
    return false;
  }
public:
  Scenario(MainWindow& win, const QString& library, QElapsedTimer& timer, qint64 qtReady)
      : clock(timer), catalog(win.findChild<Catalog*>()), model(catalog->model) {
    // All offsets share the monotonic clock started just before QApplication.
    startup["qt_ready"] = static_cast<double>(qtReady) / 1e6;
    startup["window_constructed"] = now();
    catalog->cards->viewport()->installEventFilter(this);
    catalog->table->viewport()->installEventFilter(this);
    motion.setTimerType(Qt::PreciseTimer);
    motion.setInterval(16);  // Hypothesis: approximately one scroll input per display refresh.
    connect(&motion, &QTimer::timeout, this, &Scenario::step);
    connect(model, &AssetListModel::failed, this, [this](QString error) { finish(error); });
    connect(&win, &MainWindow::initialized, this, [this, &win, library] {
      catalog->setTable(false);
      catalog->setSize(128);
      start = now();
      startup["open_begin"] = start;
      win.openLibrary(library);
    });
    connect(&win, &MainWindow::libraryReady, this, [this] {
      if (stage == First) startup["library_ready"] = now();
    });
    connect(model, &QAbstractItemModel::rowsAboutToBeInserted, this, [this] {
      if (stage == First && !model->rowCount()) startup["insert_begin"] = now();
    });
    connect(model, &AssetListModel::inserted, this, [this](int) {
      if (!model->rowCount()) finish("Empty measurement library");
      else if (stage == First && !startup.contains("insert_end")) startup["insert_end"] = now();
    });
    connect(catalog, &Catalog::traversalDone, this, [this] { catalog->cards->viewport()->update(); });
  }
};
}  // namespace

int measure(MainWindow& window, const QString& library, QElapsedTimer& clock, qint64 qtReady) {
  Scenario scenario(window, library, clock, qtReady);
  window.resize(1280, 800);
  window.show();
  return qApp->exec();
}
