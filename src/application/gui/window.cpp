#include "window.hpp"
#include <QAction>
#include <QDockWidget>
#include <QKeySequence>
#include <QMenuBar>
#include <QStatusBar>

MainWindow::MainWindow() {
  setWindowTitle(tr("Asset catalog"));
  resize(880, 560);
  setCentralWidget(new QWidget(this));
  const auto addPanel = [this](const char* name, const QString& title, Qt::DockWidgetArea area) {
    auto* dock = new QDockWidget(title, this);
    dock->setObjectName(QString::fromLatin1(name));
    dock->setWidget(new QWidget(dock));
    addDockWidget(area, dock);
    return dock;
  };
  auto* navigation = addPanel("navigation", tr("Navigation"), Qt::LeftDockWidgetArea);
  auto* details = addPanel("details", tr("Details"), Qt::RightDockWidgetArea);
  auto* jobs = addPanel("jobs", tr("Jobs"), Qt::BottomDockWidgetArea);
  resizeDocks({navigation, details}, {width() / 4, width() / 4}, Qt::Horizontal);
  resizeDocks({jobs}, {height() / 5}, Qt::Vertical);
  statusBar();
  auto* exit = menuBar()->addMenu(tr("&File"))->addAction(tr("E&xit"));
  exit->setShortcut(QKeySequence::Quit);
  connect(exit, &QAction::triggered, this, &QWidget::close);
}

bool MainWindow::hasPanels() const {
  for (const char* name : {"navigation", "details", "jobs"}) {
    if (!findChild<QDockWidget*>(QString::fromLatin1(name))) return false;
  }
  return true;
}
