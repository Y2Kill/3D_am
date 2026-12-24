#pragma once
#include "am/application/window_bulk.hpp"
#include "session.hpp"
#include <functional>
#include <QObject>
#include <QSet>

class MainWindow;
class DraftQueue;
class QDialog;
class QLabel;
class QProgressBar;
class QPushButton;
class QListWidget;

// Only the GUI thread owns the selection and draft state. The writer worker
// owns the library lock from enqueue through the last durable checkpoint.
class BulkController final : public QObject {
  Q_OBJECT
 public:
  explicit BulkController(MainWindow*);
  void open();
  void reset();
  bool finish();
  bool busy() const { return preparing || running || inspecting; }
  bool available(std::string_view id) const;
  void execute(std::string_view id);
  void reviewManager(app::WindowBulk);
  bool editLibrary(am::metadata::Request, std::function<void(QString)>);
  void review(app::WindowBulk, std::function<void()> accepted);
 signals:
  void finished();
 private:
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
  bool preparing = false, running = false, inspecting = false, closing = false;
  void inspect(app::WindowBulk);
  std::function<void()> onAccept;
  void begin(app::WindowBulk, bool abandon = false, std::function<void()> accepted = {});
  void launch();
  void showPlan();
  void startJob();
  void complete(am::Result<app::BulkResult>);
  void offer();
  void report(const app::BulkResult&);
  int dirtyCount(const app::WindowBulk&) const;
  void updateProgress(size_t, size_t, const QString&);
};
