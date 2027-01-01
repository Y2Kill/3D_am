#pragma once
#include "am/application/window_bulk.hpp"
#include "session.hpp"
#include "job_center.hpp"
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

class QTableWidget;
int renderBulkPlan(QTableWidget*, QLabel*, const AssetNames&, const am::metadata::Json&, QString verb = {},
                   const QSet<QString>& fileFields = {});

// Selection and draft state stay on the GUI thread.
class BulkController final : public QObject {
  Q_OBJECT
 public:
  explicit BulkController(MainWindow*);
  ~BulkController() override;
  am::metadata::BulkObserver observer();
  am::metadata::BulkHook resourceHook();
  void reset();
  bool hasJob() const { return running || preparing; }
  bool finish(bool wait);
  QString activity() const;
  int activityPercent() const {
    return running && assetCount ? static_cast<int>(100 * completed / assetCount) : -1;
  }
  bool writingLibrary() const { return running || editing; }
  bool busy() const { return preparing || inspecting || writingLibrary(); }
  bool available(std::string_view id) const;
  void execute(std::string_view id);
  using Return = std::function<void(bool checkAgain)>;
  void reviewManager(app::WindowBulk, Return);
  bool editLibrary(am::metadata::Request, std::function<void(QString)>);
  void review(app::WindowBulk, std::function<void()> accepted);
 signals:
  void finished();
  void activityChanged();
 private:
  friend class JobCenter;
  QStringList resultJobs, resultState;
  app::WindowBulk resultRetry;
  QPushButton* retryButton;
  void refreshRetry();
  void retry(QStringList jobs, bool fromCenter);
  QString retryReason(const app::WindowBulk&) const;
  friend void exerciseAssetEdits(bool);
  QThreadPool worker;
  std::mutex progressMutex;
  std::optional<am::metadata::BulkStep> latest;
  bool waiting = false, posted = false;
  void postProgress();
  void showWaiting();
  MainWindow* window;
  DraftQueue* drafts;
  QDialog* dialog;
  QProgressBar* bar;
  QLabel *status, *summary, *trashStatus;
  QPushButton *cancelButton, *selectButton, *undoButton, *showButton;
  QListWidget* errors;
  QSet<QString> unsuccessful;
  std::vector<std::string> undo, originalIds;
  app::WindowBulk current;
  AssetNames names;
  app::BulkTargets outstanding;
  size_t completed = 0, assetCount = 0;
  bool haveNames = false;
  std::stop_source stop, cancel;
  bool editing = false;
  bool preparing = false, running = false, inspecting = false, closing = false;
  void inspect(app::WindowBulk);
  std::function<void()> onAccept;
  Return returnToForm;
  void edit(app::WindowBulk, std::function<bool(app::WindowBulk&)>);
  void begin(app::WindowBulk, std::function<void()> accepted = {}, Return = {}, bool fromCenter = false);
  void launch();
  void showPlan();
  void startJob();
  void complete(am::Result<app::BulkResult>);
  void report(const app::BulkResult&);
  int dirtyCount(const app::WindowBulk&) const;
  void updateProgress(size_t, size_t, const QString&);
};
