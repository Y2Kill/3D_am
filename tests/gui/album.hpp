#pragma once

#include <QtTest>
#include <QAbstractButton>
#include <QScopeGuard>
#include <QAbstractItemView>
#include <QBoxLayout>
#include <QComboBox>
#include <QDockWidget>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMainWindow>
#include <QMenu>
#include <QMessageBox>
#include <QScrollBar>
#include <QScrollArea>
#include <QScreen>
#include <QListView>
#include <QToolButton>
#include <QTableView>
#include <QTreeView>
#include <QWindow>

namespace {
// These thresholds are layout hypotheses for reviewers, never pass/fail limits.
QStringList suspicions(QWidget* root) {
  QStringList hints, shortText, scroll;
  bool space = false;
  for (auto* w : root->findChildren<QWidget*>()) {
    if (w->window() != root->window() || !w->isVisible() || w->visibleRegion().isEmpty()) continue;
    auto name = w->objectName();
    if (name.isEmpty()) name = w->accessibleName();
    if (name.isEmpty()) name = w->metaObject()->className();
    if (auto* label = qobject_cast<QLabel*>(w)) {
      const auto width = label->fontMetrics().horizontalAdvance(label->text());
      if (!label->wordWrap() && label->textFormat() != Qt::RichText &&
          (label->text().endsWith("…") || width > label->contentsRect().width()))
        shortText << name;
      if (label->width() - width > root->width() / 4) space = true;
    }
    if (auto* combo = qobject_cast<QComboBox*>(w);
        combo && combo->fontMetrics().horizontalAdvance(combo->currentText()) > combo->contentsRect().width())
      shortText << name;
    if (auto* area = qobject_cast<QAbstractScrollArea*>(w)) {
      if (area->verticalScrollBar()->isVisible() || area->horizontalScrollBar()->isVisible()) scroll << name;
    }
    if (auto* view = qobject_cast<QAbstractItemView*>(w); view && view->model()) {
      auto* tree = qobject_cast<QTreeView*>(view);
      auto* table = qobject_cast<QTableView*>(view);
      auto* header = tree ? tree->header() : table ? table->horizontalHeader() : nullptr;
      const auto bounds = view->viewport()->rect();
      if (header && header->length() > 0 && header->length() * 2 < bounds.width()) {
        hints << "Narrow columns: " + name;
        space = true;
      }
      auto* model = view->model();
      const int rows = model->rowCount(view->rootIndex());
      int bottom = 0;
      for (int row = 0; row < rows; ++row) {
        for (int col = 0; col < model->columnCount(view->rootIndex()); ++col) {
          auto index = model->index(row, col, view->rootIndex());
          const auto rect = view->visualRect(index);
          if (!bounds.intersects(rect)) continue;
          bottom = qMax(bottom, rect.bottom());
          if (header && view->fontMetrics().horizontalAdvance(index.data().toString()) > rect.width())
            shortText << name;
        }
      }
      if (!rows && view->viewport()->findChildren<QLabel*>().isEmpty() &&
          bounds.width() * bounds.height() > root->width() * root->height() / 8)
        hints << "Empty area: " + name;
      if (bottom < bounds.height() / 2 && bounds.height() > 4 * view->fontMetrics().height()) space = true;
    }
  }
  for (auto* row : root->findChildren<QHBoxLayout*>()) {
    QSet<int> heights;
    QStringList names;
    for (int i = 0; i < row->count(); ++i) {
      auto* w = row->itemAt(i)->widget();
      if (!w || !w->isVisible() || w->window() != root->window()) continue;
      if (!qobject_cast<QAbstractButton*>(w) && !qobject_cast<QComboBox*>(w) && !qobject_cast<QLineEdit*>(w)) continue;
      heights.insert(w->height());
      names << (w->objectName().isEmpty() ? w->metaObject()->className() : w->objectName());
    }
    if (heights.size() > 1) hints << "Uneven row: " + names.join(", ");
  }
  if (space) {
    for (const auto& id : shortText) hints << "Short text with space: " + id;
    for (const auto& id : scroll) hints << "Scroll with space: " + id;
  }
  hints.removeDuplicates();
  return hints;
}

struct Album {
  const QString theme = qEnvironmentVariable("AM_T077_ALBUM");
  const QString profile = theme.isEmpty() ? QString() :
      theme + QString::number(qRound(100 * qEnvironmentVariable("QT_SCALE_FACTOR").toDouble()));
  QDir folder{qEnvironmentVariable("AM_SCREEN_ROOT") + "/album/" + profile};
  QJsonArray frames;

  QSet<QString> failures;
  void minimum(QWidget* root, const QString& key) {
    auto* window = root->window();
    // The title bar and borders need room on the screen too. Qt sizes its message boxes itself.
    const QMargins edges = window->windowHandle() && !qobject_cast<QMessageBox*>(window) ?
        window->windowHandle()->frameMargins() : QMargins();
    const QSize available = window->screen()->availableGeometry().marginsRemoved(edges).size();
    if (window->minimumSize() != window->minimumSize().boundedTo(available))
      failures.insert(key + " exceeds screen");
    for (auto* w : root->findChildren<QWidget*>()) {
      if (w->window() != window || !w->isVisible()) continue;
      auto* view = qobject_cast<QAbstractItemView*>(w);
      auto* button = qobject_cast<QAbstractButton*>(w);
      if (!button && !view) continue;
      if (qobject_cast<QHeaderView*>(w)) continue;
      bool cell = false;
      QList<QScrollArea*> forms;
      QAbstractItemView* owner = nullptr;
      for (auto* p = w->parentWidget(); p && p != window; p = p->parentWidget()) {
        if (auto* list = qobject_cast<QAbstractItemView*>(p)) { cell = true; owner = list; }
        if (auto* area = qobject_cast<QScrollArea*>(p)) forms << area;
      }
      const auto name = key + " " + w->objectName() + " " + w->accessibleName();
      if (button) {
        if (button->text().isEmpty() && button->icon().isNull()) continue;
        QMap<QScrollBar*, int> offsets;
        const auto save = [&](QAbstractScrollArea* area) {
          for (auto* bar : {area->horizontalScrollBar(), area->verticalScrollBar()}) offsets[bar] = bar->value();
        };
        const bool byKeyboard = (owner || !forms.isEmpty()) && button->isEnabled() &&
                                (button->focusPolicy() & Qt::TabFocus) && window->isActiveWindow();
        QPointer<QWidget> focused = QApplication::focusWidget();
        if (owner) {
          save(owner);
          const auto index = owner->indexAt(button->mapTo(owner->viewport(), button->rect().center()));
          if (!byKeyboard && index.isValid()) owner->scrollTo(index);
        }
        for (auto* area : forms) {
          save(area);
          if (!byKeyboard) area->ensureWidgetVisible(button, 1, 1);
        }
        if (byKeyboard) {
          if (button->hasFocus()) button->clearFocus();
          button->setFocus(Qt::TabFocusReason);
        }
        QString clipped;
        for (auto* p = button->parentWidget(); p; p = p->parentWidget()) {
          if (!p->rect().contains(QRect(button->mapTo(p, QPoint()), button->size()))) {
            clipped = QString(" in %1 %2x%3 at %4,%5").arg(p->metaObject()->className()).arg(p->width()).arg(p->height())
                          .arg(button->mapTo(p, QPoint()).x()).arg(button->mapTo(p, QPoint()).y());
            break;
          }
          if (p == window) break;
        }
        if (byKeyboard && focused) focused->setFocus();
        for (auto* bar : offsets.keys()) bar->setValue(offsets[bar]);
        const auto text = button->fontMetrics().size(Qt::TextShowMnemonic, button->text());
        const bool iconOnly = qobject_cast<QToolButton*>(button) &&
                              static_cast<QToolButton*>(button)->toolButtonStyle() == Qt::ToolButtonIconOnly;
        const auto needed = iconOnly || button->text().isEmpty() ? button->iconSize().boundedTo(button->sizeHint()) : text;
        if (!clipped.isEmpty() || button->width() < needed.width() || button->height() < needed.height())
          failures.insert(name + " clipped " + button->text() +
                          QString(" %1x%2").arg(button->width()).arg(button->height()) + clipped);
      } else if (!cell && forms.isEmpty() && view->model() && window->height() < available.height()) {
        int expected = 0;
        if (auto* list = qobject_cast<QListView*>(view); list && list->viewMode() == QListView::IconMode)
          expected = list->gridSize().height();
        else {
          int height = view->fontMetrics().height();
          // The Jobs panel follows its rows and may be dragged down to one.
          const int rows = view->objectName() == "activeJobs" ? 1 : 3;
          for (int i = 0; i < rows; ++i) {
            auto index = view->model()->index(i, 0, view->rootIndex());
            if (auto* table = qobject_cast<QTableView*>(view)) height = table->verticalHeader()->defaultSectionSize();
            else if (index.isValid() && view->visualRect(index).height() > 0) height = view->visualRect(index).height();
            expected += height;
          }
        }
        if (view->viewport()->height() < expected)
          failures.insert(name + QString(" rows: %1 < %2").arg(view->viewport()->height()).arg(expected));
      }
    }
  }
  void capture(QWidget* widget, QString key, QString state) {
    if (!profile.isEmpty()) QVERIFY(theme == "light" || theme == "dark");
    auto* window = widget->window();
    const QSize original = window->size();
    auto* main = qobject_cast<QMainWindow*>(window);
    const auto layout = main ? main->saveState() : QByteArray();
    auto resize = [&](QSize size) {
      window->resize(size);
      QCoreApplication::sendPostedEvents(nullptr, QEvent::LayoutRequest);
      if (window->layout()) window->layout()->activate();
      QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
      QCoreApplication::sendPostedEvents(nullptr, QEvent::LayoutRequest);
    };
    auto restore = [&] {
      resize(original);
      if (main) main->restoreState(layout);
      QCoreApplication::sendPostedEvents(nullptr, QEvent::LayoutRequest);
    };
    auto reset = qScopeGuard(restore);
    auto frame = [&](QString mode) {
      const auto path = QStringLiteral("%1.png").arg(frames.size(), 4, 10, QChar('0'));
      const auto image = widget->grab();
      QVERIFY(!image.isNull());
      QVERIFY(image.save(folder.filePath(path)));
      const auto palette = widget->palette();
      const bool dark = palette.window().color().lightness() < palette.windowText().color().lightness();
      QCOMPARE(dark, profile.startsWith("dark"));
      frames.append(QJsonObject{{"screen", key}, {"state", state}, {"size", mode},
                                {"width", widget->width()}, {"height", widget->height()},
                                {"scale", widget->devicePixelRatioF()}, {"dark", dark},
                                {"image", profile + "/" + path},
                                {"hints", QJsonArray::fromStringList(suspicions(widget))}});
    };
    if (!profile.isEmpty()) frame("normal");
    if (qobject_cast<QMenu*>(widget)) return; // Qt determines the popup size.
    resize({1, 1});  // Let Qt enforce the actual minimum, including native constraints.
    QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
    resize({1, 1});
    minimum(widget, key);
    if (profile.isEmpty()) return;
    frame("minimum");
    if (widget == window && qobject_cast<QMainWindow*>(widget) && widget->objectName() != "separateViewer") {
      for (auto size : {QSize(1920, 1080), QSize(2560, 1440)}) {
        restore();
        resize(size);
        QCOMPARE(window->size(), size);
        if (key == "table" && state != "empty") {
          // The resize schedules the catalog's viewport timer. Wait for the
          // real fit instead of taking the first frame at the old width.
          auto* table = widget->findChild<QTableView*>("table");
          QVERIFY(table && table->isVisible());
          auto* header = table->horizontalHeader();
          QTRY_VERIFY2_WITH_TIMEOUT(header->length() == table->viewport()->width(),
              qPrintable(QString("window=%1 header=%2 viewport=%3 title=%4").arg(size.width())
                  .arg(header->length()).arg(table->viewport()->width()).arg(header->sectionSize(0))), 90000);
        }
        frame(QString::number(size.width()));
      }
    }
  }

  void finish() {
    for (const auto& problem : failures) qWarning() << "Minimum:" << problem;
    QVERIFY(failures.isEmpty());
    if (profile.isEmpty()) return;
    QFile file(folder.filePath("frames.json"));
    QVERIFY(file.open(QIODevice::WriteOnly));
    const auto data = QJsonDocument(frames).toJson();
    QCOMPARE(file.write(data), data.size());
    QVERIFY(file.flush());
  }
};
}  // namespace
