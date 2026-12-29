#include "catalog.hpp"
#include "inspector.hpp"
#include <QKeyEvent>
#include "search.hpp"
#include <QLineEdit>
#include <QMenu>
#include <QToolButton>
#include <QTreeWidget>
#include "measure.hpp"
#include <QMetaEnum>
#include <QThread>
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

// Bracket delivery, including the view's viewport event filter, without
// re-sending Paint or moving the queued timestamp used by R-6.
bool MeasureApplication::notify(QObject* receiver, QEvent* event) {
  if (!QThread::isMainThread() || !viewport) return QApplication::notify(receiver, event);
  const auto type = event->type();
  const auto name = receiver->metaObject()->className();
  const auto begin = clock->nsecsElapsed();
  const bool handled = QApplication::notify(receiver, event);
  const auto end = clock->nsecsElapsed();
  if (type == QEvent::UpdateRequest && qobject_cast<MainWindow*>(receiver)) {
    QMutexLocker lock(&marksMutex);
    if (!marks.contains("first_update_begin")) {
      marks["first_update_begin"] = static_cast<double>(begin) / 1e6;
      marks["first_update_end"] = static_cast<double>(end) / 1e6;
    }
  }
  if (firstPaint == event && receiver == viewport) {
    exitNs = end;
    firstPaint = nullptr;
  } else if (viewport && exitNs) {
    // Only the tail of an enclosing backing-store event falls in this interval.
    const auto duration = end - std::max(begin, exitNs);
    if (duration >= 5000000) {
      events.append(QJsonObject{{"receiver", QString::fromLatin1(name)},
        {"type", QString::fromLatin1(QMetaEnum::fromType<QEvent::Type>().valueToKey(type))},
        {"type_id", int(type)}, {"enclosing", begin < exitNs},
        {"ms", static_cast<double>(duration) / 1e6}});
    }
  }
  return handled;
}

namespace {
double ms(qint64 ns) { return static_cast<double>(ns) / 1e6; }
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
  enum Stage {
    First,
    Small,
    Large,
    Scroll,
    End,
    Sort,
    Table,
    Cards,
    Reload,
    All,
    Text,
    Facet,
    Navigation,
    Viewer,
    Finished
  };
  Stage stage = First;
  QElapsedTimer& clock;
  Catalog* catalog;
  AssetListModel* model;
  double start = 0, previous = 0;
  QJsonArray frames, pages;
  QJsonObject result, startup, selectionTrace;
  QJsonArray samples;
  qint64 totalPaint = 0, maxPaint = 0;
  MeasureApplication& app = *static_cast<MeasureApplication*>(qApp);
  const QString mode = QApplication::arguments().value(2);
  const bool compare = mode != "viewer" && mode != "catalog" && mode != "search";
  QAbstractItemView* scrollView() const {
    return compare && mode != "cards" ? static_cast<QAbstractItemView*>(catalog->table) : catalog->cards;
  }
  qint64 cachePeak = 0;
  QString selected;
  int boundary = 0;
  QTimer motion;
  double now() const { return static_cast<double>(clock.nsecsElapsed()) / 1e6; }
  void finish(QString error = {}) {
    if (stage == Finished) return;
    motion.stop();
    app.viewport = nullptr;
    catalog->observePaint = {};
    stage = Finished;
    const auto end = app.fontTrace.endNs.load(std::memory_order_acquire);
    if (end > 0) {
      const auto& trace = app.fontTrace;
      result["font_warmup"] = QJsonObject{{"begin_ms", ms(trace.startNs)},
        {"families_ms", ms(trace.familiesNs - trace.startNs)}, {"end_ms", ms(end)},
        {"duration_ms", ms(end - trace.startNs)},
        {"end_minus_library_ready_ms", ms(end) - startup["library_ready"].toDouble()}};
    }
    result["page_ms"] = pages;
    result["frame_ms"] = frames;
    result["peak_bytes"] = peak();
    if (!result.contains("assets")) result["assets"] = model->total();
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
    scrollView()->scrollTo(model->index(next, 0), QAbstractItemView::PositionAtTop);
    if (last == model->rowCount()-1 && !model->more() && !model->busy()) endScroll();
  }
  void endScroll() {
    motion.stop();
    stage = End;
    start = now();
    if (compare) {
      result["image_cache_peak_bytes"] = cachePeak;
      result["requests"] = model->requests;
    }
    catalog->goToEnd();
    scrollView()->viewport()->update();
  }
  void advanceSearch() {
    auto* bar = catalog->searchBar;
    if (stage == Text && result.contains("search_ms") && !bar->counting) {
      auto* menu = bar->findChild<QToolButton*>("facet_format")->menu();
      if (menu->isEmpty()) return finish("Missing format facet");
      auto* choice = menu->actions().first();
      result["facet_value"] = choice->text();
      stage = Facet;
      start = now();
      choice->trigger();
    } else if (stage == Facet && result.contains("facet_page_ms") && result.contains("facet_counts_ms") &&
               bar->navigationReady) {
      auto* tree = bar->tree;
      auto groups = tree->findItems("Tags", Qt::MatchStartsWith | Qt::MatchRecursive);
      if (groups.empty() || !groups.first()->childCount()) return finish("Missing tags");
      auto* item = groups.first()->child(0);
      groups.first()->setExpanded(true);
      result["tree_value"] = item->text(0);
      stage = Navigation;
      start = now();
      emit tree->itemClicked(item, 0);
    }
  }
  void painted(Stage captured, int rows, bool ready, int visible, int images, int hits, int last,
               int selectedAtPaint, bool doneAtPaint) {
    if (stage != captured || !rows) return;
    const double at = now();
    switch (stage) {
      case First: {
        result["main_to_first_ms"] = at;
        const auto time = std::chrono::system_clock::now().time_since_epoch();
        result["first_epoch_us"] = std::chrono::duration_cast<std::chrono::microseconds>(time).count();
        {
          QMutexLocker lock(&app.marksMutex);
          for (auto it = app.marks.constBegin(); it != app.marks.constEnd(); ++it)
            startup[it.key()] = it.value();
        }
        result["startup_offsets_ms"] = startup;
        start = startup["open_begin"].toDouble();
        app.viewport = nullptr;
        catalog->observePaint = {};
        result["paint_trace"] = QJsonObject{{"exit_ms", ms(app.exitNs)}, {"events_ge_5ms", app.events},
          {"delegate_ms", ms(totalPaint)}, {"max_card_ms", ms(maxPaint)}, {"cards", samples}};
        stage = compare ? Large : Small;
        // query-v1 adds a file for each generated image. Find two real
        // adjacent covers before timing selection and the Right key.
        if (mode == "viewer") catalog->setSort(AssetListModel::Files, Qt::DescendingOrder);
        scrollView()->viewport()->update();
        break;
      }
      case Small:
      case Large: {
        if (!ready) return;
        if (mode == "viewer") {
          for (int i = last - visible + 1; i < last; ++i) {
            const auto* cover = model->cover(i);
            const auto* next = model->cover(i + 1);
            if (!cover || cover->image.isNull() || !next || next->image.isNull()) continue;
            stage = Viewer;
            result["asset_id"] = model->row(i).id;
            result["next_id"] = model->row(i + 1).id;
            start = now();
            catalog->selection->setCurrentIndex(model->index(i, 0), QItemSelectionModel::ClearAndSelect);
            return;
          }
          return finish("No adjacent decodable covers in the first visible range");
        }
        if (compare) {
          result["variant"] = mode;
          result["visible"] = visible;
          cachePeak = model->cachedImageBytes();
          stage = Scroll;
          boundary = model->pageSize;
          start = previous = at;
          motion.start();
          break;
        }
        const bool small = stage == Small;
        result[small ? "small" : "large"] = QJsonObject{{"fill_ms", at-start}, {"visible",visible},
                                                       {"images",images}, {"hits",hits}};
        QJsonArray ids;
        for (int i = last-visible+1; i <= last; ++i) {
          const auto* image = model->cover(i);
          if (image && !image->image.isNull()) ids.append(model->row(i).id);
        }
        result[small ? "small_image_ids" : "large_image_ids"] = ids;
        start = at;
        if (small) {
          stage = Large;
          catalog->setSize(app::default_thumbnail_sizes[2]);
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
        if (compare) return finish();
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
        // A queued paint acknowledgement can be overtaken by the final page.
        // Wait for a frame that actually contains the committed selection.
        if (!doneAtPaint && selectionTrace.contains("completed_ms")) {
          selectionTrace["superseded_paint_rows"] = rows;
          selectionTrace["superseded_paint_selected"] = selectedAtPaint;
          catalog->cards->viewport()->update();
          break;
        }
        selectionTrace["rows_at_paint"] = rows;
        selectionTrace["selected_at_paint"] = selectedAtPaint;
        selectionTrace["rows_after_paint"] = model->rowCount();
        selectionTrace["selected"] = catalog->selectionCount();
        selectionTrace["has_cursor"] = model->more();
        selectionTrace["elapsed_ms"] = at-start;
        selectionTrace["cancelled"] = !selectionTrace.contains("completed_ms");
        result["selection_trace"] = selectionTrace;
        if (selectionTrace["cancelled"].toBool()) return finish("Selection cancelled");
        if (selectedAtPaint != rows || model->rowCount() != rows ||
            catalog->selectionCount() != rows || model->more()) return finish("Incomplete selection");
        result["select_all_ms"] = at-start;
        if (QApplication::arguments().value(2) != "search") return finish();
        result["assets"] = rows;
        catalog->selection->clear();
        stage = Text;
        start = now();
        catalog->searchBar->edit->setText("health:ok");
        emit catalog->searchBar->edit->textEdited("health:ok");
        break;
      case Text:
        if (!result.contains("search_ms")) result["search_ms"] = at - start;
        advanceSearch();
        break;
      case Facet:
        if (!result.contains("facet_page_ms")) result["facet_page_ms"] = at - start;
        advanceSearch();
        break;
      case Navigation:
        result["tree_page_ms"] = at - start;
        finish();
        break;
      case Viewer:
      case Finished: break;
    }
  }
  bool eventFilter(QObject* source, QEvent* event) override {
    if (event->type() != QEvent::Paint || stage == Finished ||
        source != (stage == Table ? catalog->table->viewport() : scrollView()->viewport())) return false;
    if (stage == First && model->rowCount() && !startup.contains("paint_begin")) {
      startup["paint_begin"] = now();
      app.firstPaint = event;
      catalog->observePaint = [this](const Catalog::PaintSample& s) {
        if (app.exitNs) return;
        totalPaint += s.total;
        maxPaint = std::max(maxPaint, s.total);
        samples.append(QJsonObject{{"row", s.row}, {"title", model->row(s.row).title}, {"image", s.image},
          {"lookup_ms", ms(s.lookup)}, {"preview_ms", ms(s.preview)}, {"before_title_ms", ms(s.beforeTitle)},
          {"elide_ms", ms(s.elide)}, {"draw_title_ms", ms(s.drawTitle)}, {"total_ms", ms(s.total)}});
      };
    }
    auto [first, last] = catalog->visibleRange();
    int images = 0, hits = 0;
    bool ready = last >= first;
    if (stage == Small || stage == Large) {
      for (int i = first; i <= last; ++i) {
        const auto* cover = model->cover(i);
        if (!cover || cover->kind == Cover::PendingModel) { ready = false; break; }
        if (!cover->image.isNull()) ++images;
        if (cover->hit) ++hits;
      }
    }
    const int selectedAtPaint = stage == All ? catalog->selectionCount() : 0;
    const bool doneAtPaint = stage == All && selectionTrace.contains("completed_ms");
    if (stage == Text && catalog->searchBar->query.at("where").is_null()) return false;
    // Queue the timestamp after the viewport's paint handler returns.
    QTimer::singleShot(0, this, [=, this, captured = stage, rows = model->rowCount()] {
      painted(captured, rows, ready, last-first+1, images, hits, last, selectedAtPaint, doneAtPaint);
    });
    return false;
  }
public:
  Scenario(MainWindow& win, QElapsedTimer& timer, qint64 qtReady)
      : clock(timer), catalog(win.findChild<Catalog*>()), model(catalog->model) {
    if (mode == "viewer") {
      auto* panel = catalog->inspector;
      connect(panel, &Inspector::filesReady, this, [this] { result["files_ms"] = now()-start; });
      connect(panel, &Inspector::detailsReady, this, [this] { result["details_ms"] = now()-start; });
      connect(panel, &Inspector::imageReady, this, [this](bool full) {
        result[full ? "full_ms" : "thumbnail_ms"] = now()-start;
        if (!full) return;
        QTimer::singleShot(0, this, [this] {
          start = now();
          QKeyEvent enter(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
          QApplication::sendEvent(catalog->cards, &enter);
        });
      });
      connect(panel, &Inspector::viewerPainted, this, [this] {
        const auto interval = now()-start;
        if (result.contains("enter_ms")) {
          result["next_ms"] = interval;
          QTimer::singleShot(0, this, [this] { finish(); });
        } else {
          result["enter_ms"] = interval;
          QTimer::singleShot(0, this, [this] {
            start = now();
            QKeyEvent right(QEvent::KeyPress, Qt::Key_Right, Qt::NoModifier);
            QApplication::sendEvent(catalog->inspector->viewer, &right);
          });
        }
      });
      QTimer::singleShot(60000, this, [this] { finish("Viewer scenario timed out"); });
    }
    // All offsets share the monotonic clock started just before QApplication.
    startup["qt_ready"] = static_cast<double>(qtReady) / 1e6;
    startup["window_constructed"] = now();
    app.clock = &clock;
    app.viewport = scrollView()->viewport();
    if (compare) connect(model, &AssetListModel::coverReady, this, [this] {
      if (stage == Scroll) cachePeak = std::max(cachePeak, model->cachedImageBytes());
    });
    catalog->cards->viewport()->installEventFilter(this);
    catalog->table->viewport()->installEventFilter(this);
    connect(catalog->searchBar, &Search::facetsReady, this, [this] {
      if (stage == Facet) result["facet_counts_ms"] = now() - start;
      QTimer::singleShot(0, this, &Scenario::advanceSearch);
    });
    connect(catalog->searchBar, &Search::availabilityChanged, this, [this] {
      if (stage == Facet) QTimer::singleShot(0, this, &Scenario::advanceSearch);
    });
    motion.setTimerType(Qt::PreciseTimer);
    motion.setInterval(16);  // Hypothesis: approximately one scroll input per display refresh.
    connect(&motion, &QTimer::timeout, this, &Scenario::step);
    connect(model, &AssetListModel::failed, this, [this](QString error) { finish(error); });
    connect(&win, &MainWindow::initialized, this, [this] {
      if (compare && mode != "cards") {
        catalog->setTable(true);
        catalog->setRowHeight(mode.toInt());
        catalog->showThumbnails(true);
      } else {
        catalog->setTable(false);
        catalog->setSize(compare ? app::default_thumbnail_sizes[2] : app::default_thumbnail_sizes[0]);
      }
      startup["initialized"] = now();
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
    connect(catalog, &Catalog::traversalDone, this, [this] {
      if (stage == All) {
        selectionTrace["completed_ms"] = now()-start;
        selectionTrace["selected_at_completion"] = catalog->selectionCount();
      }
      scrollView()->viewport()->update();
    });
  }
};
}  // namespace

int measure(MainWindow& window, QElapsedTimer& clock, qint64 qtReady) {
  Scenario scenario(window, clock, qtReady);
  window.resize(1280, 800);
  window.showOnStartup();
  return qApp->exec();
}
