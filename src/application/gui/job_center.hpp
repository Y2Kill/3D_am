#pragma once
#include <QDialog>
#include <QJsonObject>
#include <QPointer>
#include <QSet>
#include <QThreadPool>
#include <QTimer>

#include "job_updates.hpp"
#include "am/application/window_bulk.hpp"
#include "am/storage/library/backup.hpp"
#include "session.hpp"

class MainWindow;
class ScanRow;
struct ImportActivity;
class QDockWidget;
class QToolButton;
class QTreeWidget;
class QTreeWidgetItem;
class QButtonGroup;
class QLabel;
class QProgressBar;
class QCheckBox;
class QLineEdit;
class QVBoxLayout;

// Stored UTC time as shown to the user.
QString localTime(const QString& iso, bool full = false);
struct AssetNames {
  QMap<QString, QString> labels, originals, titles;
  QString display(const QString& id) const;
};
AssetNames readAssetNames(const std::filesystem::path&, const std::string& library, const QSet<QString>& ids);
struct JobRow {
  am::contracts::JobRecord job;
  QJsonObject params, result, decision;
  QString source, title, group, backupResult;
  QStringList warnings;
  QSet<QString> assets, errors;
  bool attention = false, invalid = false;
  double rate = 0;
};
// Owned by one open library. Only the serial library reader resolves
// candidates. A missing or unreadable plan also occupies its digest.
class JobSourceNames {
 public:
  using Names = std::map<std::string, std::string>;
  template<class Read>
  QString lookup(const std::string& digest, const std::string& candidate, Read read) {
    auto [it, inserted] = plans.try_emplace(digest);
    if (inserted) {
      auto loaded = read();
      if (loaded) it->second = std::move(*loaded);
    }
    const auto name = it->second.find(candidate);
    return name == it->second.end() ? QString{} : QString::fromStdString(name->second);
  }

 private:
  std::map<std::string, Names> plans;
};
struct JobSnapshot {
  std::optional<am::library::BackupSchedule> schedule;
  std::shared_ptr<JobSourceNames> sources;
  AssetNames assets;
  QMap<QString, JobRow> entries;
  QStringList order;
  // The opening read leaves import plans alone; the next poll reads the names.
  bool namesPending = false;
};
am::Result<std::shared_ptr<JobSnapshot>> readJobs(const std::filesystem::path&, const QString&, bool safe,
                                                  std::shared_ptr<JobSourceNames>);
bool hasClearableJobs(const JobSnapshot&);
JobRow describeJob(const am::contracts::JobRecord&, QString source = {});

class JobWaitDialog final : public QDialog {
  Q_OBJECT
 public:
  explicit JobWaitDialog(QWidget* parent, QString title = {}, QString pauseText = {});
  void setActivity(const QString&, int percent = -1);
 private:
  QLabel* activity;
  QProgressBar* bar;
};

class JobCenter final : public QDialog {
  Q_OBJECT
 public:
  explicit JobCenter(MainWindow*);
  void setImportActivity(const ImportActivity&);
  void installDock(QDockWidget*);
  void openCenter(QString id = {}, bool questions = false);
  std::shared_ptr<JobSourceNames> sourceNames() const { return rows.sources; }
  quint64 revision() const { return eventNumber; }
  void apply(const Snapshot&, bool poll);
  void reset();
  bool hasWork() const;
  bool drained() const;
  QString closingSummary(const QString& library, bool bulk) const;
  int activityPercent() const;
  QString activity() const;
  void startQueue(bool submitted = false);
  bool copying() const;
  void pollBackup();
  void join();
  void retentionChanged(int days);
  void sizeDock();
  void dockDragged();
  void dockRestored() {
    dockTarget = 0;
    sizeDock();
  }
  std::function<std::string()> cutoff() const;
  void verify();
  bool canApply(const QString& verb) const;
  void applySelection(const QString& verb);
  bool writable() const { return blocked.isEmpty() && windowReady; }

 signals:
  void activityChanged();
  void recordsChanged();
  void queueFailed(const QString& reason);

 private:
  friend class FileActions;
  friend class BulkController;
  QSet<QString> retried;
  app::WindowBulk retryFor(const QStringList&) const;
  QStringList retryState(const QStringList&) const;
  friend class WorkingCopies;
  friend class ImportReview;
  friend class BackupDialog;
  using State = am::contracts::JobState;
  using Work = std::function<am::Result<void>(app::WindowOwner&)>;
  MainWindow* window;
  QPointer<JobUpdates> updates;
  QThreadPool commands, queueWorker;
  std::shared_ptr<std::atomic_int> historyDays = std::make_shared<std::atomic_int>(30);
  QTimer scheduleTimer;
  bool checkingBackup = false;
  bool starting = false, again = false;
  void updateClear();
  void clearFinished();
  JobSnapshot rows;
  // GUI submissions can emit events before the serial plan reader catches up.
  QMap<QString, QMap<QString, QString>> submittedNames;
  void retainName(JobRow&, const JobRow* previous) const;
  quint64 eventNumber = 0;
  QMap<QString, quint64> lastEvent;
  QString blocked;
  bool windowReady = false, pending = false, foreign = false;
  QTimer repaintJobs;
  QMap<QString, QStringList> children, groups;
  QStringList visible;
  QMap<QString, QTreeWidgetItem*> items;
  QButtonGroup* filters;
  QStringList filterLabels;
  QLabel* emptyTable;
  QLineEdit* search;
  QTreeWidget* tree;
  ScanRow *centerScan, *dockScan = nullptr;
  void showScan();
  QTreeWidget* dockList = nullptr;
  QLabel *empty = nullptr, *dockNotice = nullptr;
  QToolButton* running = nullptr;
  QString current;
  QMap<QString, QTreeWidgetItem*> dockItems;
  void updateDock();
  int dockTarget = 0;
  int dockLimit() const;
  QLabel *notice, *count, *heading, *progressText;
  QCheckBox* older;
  QProgressBar* progress;
  QVBoxLayout* details;
  QWidget* actions = nullptr;
  QPushButton* clear;
  void hideEvent(QHideEvent*) override;
  QMap<State, QIcon> symbols;
  QIcon symbol(State);
  void receive(const am::jobs::JobEvent&);
  void refreshRows();
  void fill(QString select = {});
  void more(int limit);
  void describe();
  void updateProgress(const QString&);
  QString stateText(const QString&) const;
  static QString questionText(const QString& kind);
  QString primary(const QString&) const;
  QString title(const QString&) const;
  QString progressLabel(const QString&, bool details = false) const;
  int percent(const QString&) const;
  void setProgress(QTreeWidgetItem*, const QString&) const;
  QString selected() const;
  QStringList selection() const;
  QStringList targets(const QStringList&, const QString& verb) const;
  QStringList contextSelection;
  QLabel* batchNotice;
  void contextActions(QTreeWidget*, QPoint);
  void batch(QStringList, QString verb);
  void dispatch(Work, std::function<void()> completed = {});
  void control(QString, QString);
  void result(const QString&, bool errors);
  void technical(const QString&);
  QStringList family(const QString&) const;
  QString neighbour(const QString&, int direction) const;
};
