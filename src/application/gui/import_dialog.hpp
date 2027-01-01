#pragma once
#include <QDialog>
#include <QPointer>
#include <QThreadPool>
#include <QTimer>
#include <mutex>
#include "am/services/import/draft.hpp"

class MainWindow;
class ImportReview;
class QCheckBox;
class QComboBox;
class QLabel;
class QListWidget;
class QStackedWidget;
class QToolButton;

class ImportDialog final : public QDialog {
  Q_OBJECT
 public:
  explicit ImportDialog(MainWindow*);
  ~ImportDialog() override;
  bool allowClose();
  void addSources(const QStringList& paths);

 private:
  friend class ImportReview;
  MainWindow* window;
  QStackedWidget* pages;
  QSize planSize{1100, 680};
  bool eventFilter(QObject*, QEvent*) override;
  QWidget *sources, *scanning;
  ImportReview* review;
  QListWidget* paths;
  QComboBox* profile;
  QCheckBox* hashes;
  QPushButton *scan, *cancel;
  QLabel *stage, *location, *notice;
  QPointer<QToolButton> activity;
  QThreadPool worker;
  std::stop_source stop;
  QTimer progressTimer;
  std::mutex mutex;
  am::import::ScanProgress progress;
  void dragEnterEvent(QDragEnterEvent*) override;
  void dropEvent(QDropEvent*) override;
  void start();
  void report(const QString&);
  void showActivity();
  bool newScan();
  bool discard(bool replace);
};
