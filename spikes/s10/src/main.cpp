// S10 probe: QMainWindow + docks + lazy icon list + optional QOpenGLWidget + tr().
#include <QApplication>
#include <QDockWidget>
#include <QElapsedTimer>
#include <QGuiApplication>
#include <QLabel>
#include <QListView>
#include <QMainWindow>
#include <QPainter>
#include <QScrollBar>
#include <QStyledItemDelegate>
#include <QTranslator>
#include <QTimer>
#include <cstdio>
#include <cstring>

#include "probe_model.hpp"
#ifdef PROBE_WITH_GL
#include "gl_view.hpp"
#endif

namespace {

class TileDelegate final : public QStyledItemDelegate {
 public:
  using QStyledItemDelegate::QStyledItemDelegate;
  void paint(QPainter* p, const QStyleOptionViewItem& opt, const QModelIndex& idx) const override {
    const QRect r = opt.rect.adjusted(4, 4, -4, -20);
    p->fillRect(r, QColor(70, 110, 160));
    p->drawText(opt.rect.adjusted(0, opt.rect.height() - 18, 0, 0), Qt::AlignCenter, idx.data().toString());
  }
  QSize sizeHint(const QStyleOptionViewItem&, const QModelIndex&) const override { return {96, 96}; }
};

class ProbeWindow final : public QMainWindow {
  Q_OBJECT
 public:
  ProbeWindow() {
    setWindowTitle(tr("Assets"));
    list = new QListView(this);
    list->setViewMode(QListView::IconMode);
    list->setUniformItemSizes(true);
    list->setResizeMode(QListView::Adjust);
    list->setItemDelegate(new TileDelegate(list));
    model = new ProbeModel(250000, 1000, list);
    list->setModel(model);
    setCentralWidget(list);
    for (const char* name : {"Navigation", "Properties", "Jobs"}) {
      auto* dock = new QDockWidget(QString::fromLatin1(name), this);
      dock->setWidget(new QLabel(QString::fromLatin1(name), dock));
      addDockWidget(Qt::LeftDockWidgetArea, dock);
    }
#ifdef PROBE_WITH_GL
    gl = new GlView(this);
    auto* dock = new QDockWidget(QStringLiteral("Viewport"), this);
    dock->setWidget(gl);
    addDockWidget(Qt::RightDockWidgetArea, dock);
#endif
    resize(1280, 800);
  }
  QListView* list = nullptr;
  ProbeModel* model = nullptr;
#ifdef PROBE_WITH_GL
  GlView* gl = nullptr;
#endif
};

int selftest(ProbeWindow& w) {
  QElapsedTimer t;
  t.start();
  w.show();
  QApplication::processEvents();
  // Scroll to the end repeatedly; the view calls fetchMore while the bar is at its maximum.
  int guard = 0;
  while (w.model->canFetchMore({}) && guard++ < 1000) {
    w.list->scrollToBottom();
    QApplication::processEvents();
    if (w.model->canFetchMore({}) && w.list->verticalScrollBar()->value() == w.list->verticalScrollBar()->maximum())
      w.model->fetchMore({});  // offscreen may not repaint; drive the same path explicitly
  }
  const int rows = w.model->rowCount();
  std::printf("platform=%s\n", qPrintable(QGuiApplication::platformName()));
  std::printf("qt_version=%s\n", qVersion());
  std::printf("rows=%d fetches=%d scroll_ms=%lld\n", rows, w.model->fetches(), static_cast<long long>(t.elapsed()));
  std::printf("title=%s\n", qPrintable(w.windowTitle()));
  int rc = rows == 250000 ? 0 : 1;
#ifdef PROBE_WITH_GL
  const QImage frame = w.gl->grabFramebuffer();
  std::printf("gl_initialized=%d frames=%d frame=%dx%d\n", w.gl->initialized() ? 1 : 0, w.gl->frames(), frame.width(),
              frame.height());
  if (!w.gl->initialized()) std::printf("gl_failure=%s\n", qPrintable(w.gl->failure()));
#else
  std::printf("gl=not_built\n");
#endif
  std::printf("selftest=%s\n", rc == 0 ? "ok" : "fail");
  return rc;
}

}  // namespace

int main(int argc, char** argv) {
  bool self = false;
  for (int i = 1; i < argc; ++i)
    if (std::strcmp(argv[i], "--selftest") == 0) self = true;
  if (self && qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM")) qputenv("QT_QPA_PLATFORM", "offscreen");
  QApplication app(argc, argv);
#ifdef PROBE_WITH_LINGUIST
  QTranslator tr;
  const bool loaded = tr.load(QStringLiteral(":/i18n/am_qt_probe_de.qm"));
  if (self && qEnvironmentVariable("PROBE_LANG") == QStringLiteral("de") && loaded) app.installTranslator(&tr);
  if (self) std::printf("qm_loaded=%d\n", loaded ? 1 : 0);
#endif
  ProbeWindow w;
  if (self) return selftest(w);
  w.show();
  return app.exec();
}

#include "main.moc"
