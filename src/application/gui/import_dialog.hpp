#pragma once
#include <QDialog>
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
  QWidget *sources, *scanning;
  ImportReview* review;
  QListWidget* paths;
  QComboBox* profile;
  QCheckBox* hashes;
  QPushButton *scan, *cancel;
  QLabel *stage, *location, *notice;
  QThreadPool worker;
  std::stop_source stop;
  QTimer progressTimer;
  std::mutex mutex;
  am::import::ScanProgress progress;
  void dragEnterEvent(QDragEnterEvent*) override;
  void dropEvent(QDropEvent*) override;
  void start();
  void report(const QString&);
  bool newScan();
  bool discard(bool replace);
};
