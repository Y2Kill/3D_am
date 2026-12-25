#pragma once
#include <QDialog>
#include <QJsonObject>
#include <QPointer>
#include <QSet>
#include <QThreadPool>
#include <QTimer>

#include "job_updates.hpp"
#include "session.hpp"

class MainWindow;
class QDockWidget;
class QToolButton;
class QTreeWidget;
class QTreeWidgetItem;
class QListWidget;
class QLabel;
class QProgressBar;
class QCheckBox;
class QLineEdit;
class QVBoxLayout;

struct JobRow {
  am::contracts::JobRecord job;
  QJsonObject params, result, decision;
  QString source, title, group;
  QStringList warnings;
  QSet<QString> assets, errors;
  bool attention = false, invalid = false;
  double rate = 0;
};
struct JobSnapshot {
  QMap<QString, JobRow> entries;
  QStringList order;
};
am::Result<std::shared_ptr<JobSnapshot>> readJobs(const std::filesystem::path&, const QString&, bool safe);
JobRow describeJob(const am::contracts::JobRecord&, QString source = {});

class JobCenter final : public QDialog {
  Q_OBJECT
 public:
  explicit JobCenter(MainWindow*);
  void installDock(QDockWidget*);
  void openCenter(QString id = {}, bool questions = false);
  quint64 revision() const { return eventNumber; }
  void apply(const Snapshot&, bool poll);
  void reset();
  bool hasWork() const;
  void startQueue();
  void join();
  void retentionChanged(int days);
  std::function<std::string()> cutoff() const;
  void verify();
  bool writable() const { return blocked.isEmpty() && windowReady; }

 private:
  using State = am::contracts::JobState;
  using Work = std::function<am::Result<void>(app::WindowOwner&)>;
  MainWindow* window;
  QPointer<JobUpdates> updates;
  QThreadPool commands, queueWorker;
  std::shared_ptr<std::atomic_int> historyDays = std::make_shared<std::atomic_int>(30);
  bool starting = false;
  void clearFinished();
  JobSnapshot rows;
  quint64 eventNumber = 0;
  QMap<QString, quint64> lastEvent;
  QString blocked;
  bool windowReady = false, pending = false;
  QTimer repaintJobs;
  QMap<QString, QStringList> children, groups;
  QStringList visible;
  QMap<QString, QTreeWidgetItem*> items;
  QListWidget* filters;
  QLineEdit* search;
  QTreeWidget* tree;
  QTreeWidget* dockList = nullptr;
  QLabel *empty = nullptr, *dockNotice = nullptr;
  QToolButton* running = nullptr;
  QString current;
  QMap<QString, QTreeWidgetItem*> dockItems;
  void updateDock();
  QLabel *notice, *count, *heading, *progressText;
  QCheckBox* older;
  QProgressBar* progress;
  QVBoxLayout* details;
  QWidget* actions = nullptr;
  QPushButton* clear;
  void hideEvent(QHideEvent*) override;
  void receive(const am::jobs::JobEvent&);
  void refreshRows();
  void fill(QString select = {});
  void more(int limit);
  void describe();
  void updateProgress(const QString&);
  QString primary(const QString&) const;
  QString title(const QString&) const;
  QString progressLabel(const QString&) const;
  QString selected() const;
  void dispatch(Work, std::function<void()> completed = {});
  void control(QString, QString);
  void result(const QString&, bool errors);
  void technical(const QString&);
  QStringList family(const QString&) const;
  QString neighbour(const QString&, int direction) const;
};
