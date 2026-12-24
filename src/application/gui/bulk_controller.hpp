#pragma once
#include "am/application/window_bulk.hpp"
#include "session.hpp"
#include "am/services/metadata/bulk.hpp"
#include <QThreadPool>
#include <functional>
#include <mutex>
#include <QObject>
#include <QSet>

class MainWindow;
class DraftQueue;
class QDialog;
class QLabel;
class QProgressBar;
class QPushButton;
class QListWidget;

// Selection and draft state stay on the GUI thread.
class BulkController final : public QObject {
  Q_OBJECT
 public:
  explicit BulkController(MainWindow*);
  ~BulkController() override;
  void open();
  void offer();
  am::metadata::BulkObserver observer();
  void reset();
  bool hasJob() const { return running || preparing; }
  bool finish(bool wait);
  bool writingLibrary() const { return running || editing; }
  bool busy() const { return preparing || inspecting || writingLibrary(); }
  bool available(std::string_view id) const;
  void execute(std::string_view id);
  void reviewManager(app::WindowBulk);
  bool editLibrary(am::metadata::Request, std::function<void(QString)>);
  void review(app::WindowBulk, std::function<void()> accepted);
 signals:
  void finished();
 private:
  QThreadPool worker;
  std::mutex progressMutex;
  std::optional<am::metadata::BulkStep> latest;
  MainWindow* window;
  DraftQueue* drafts;
  QDialog* dialog;
  QProgressBar* bar;
  QLabel *status, *summary, *trashStatus;
  QPushButton *cancelButton, *selectButton, *undoButton, *resumeButton, *dropButton, *showButton;
  QListWidget* errors;
  QSet<QString> unsuccessful;
  std::vector<std::string> undo;
  app::WindowBulk current, pending;
  std::stop_source stop, cancel;
  bool editing = false;
  bool preparing = false, running = false, inspecting = false, closing = false;
  void inspect(app::WindowBulk);
  std::function<void()> onAccept;
  void begin(app::WindowBulk, bool abandon = false, std::function<void()> accepted = {});
  void launch();
  void showPlan();
  void startJob();
  void complete(am::Result<app::BulkResult>);
  void report(const app::BulkResult&);
  int dirtyCount(const app::WindowBulk&) const;
  void updateProgress(size_t, size_t, const QString&);
};
