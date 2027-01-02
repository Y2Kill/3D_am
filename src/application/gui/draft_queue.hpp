#pragma once
#include <functional>
#include <QElapsedTimer>
#include "am/application/edit_draft.hpp"
#include "am/application/window_bulk.hpp"
#include "asset_model.hpp"
#include "am/services/catalog/query.hpp"
#include <QThreadPool>

class MainWindow;
class QToolButton;
class QLabel;

class DraftQueue final : public QObject {
  Q_OBJECT
 public:
  explicit DraftQueue(MainWindow*);
  ~DraftQueue() override;
  void bind();
  void open();
  void reset();
  void leave(const QString&);
  void select(const QString&);
  bool finish();
  bool editable() const;
  bool hasChanges() const { return !entries.empty() || pending || writing || dismissing || !dismissals.empty(); }
  void review(const nlohmann::json&, const nlohmann::json& items, const std::string& action);
  bool reviewing(const QString& id) const;
  QString decision(const QString& id, const nlohmann::json& snapshot) const;
  bool canWrite() const;
  bool canDiscard() const;
  void writeAll();
  void discardAll();
  void retry(const QString&);
  void discard(const QString&);
  QString add(const nlohmann::json& details, am::metadata::Request);
  QString addTogether(const nlohmann::json&, std::vector<am::metadata::Request>);
  nlohmann::json overlay(const nlohmann::json&) const;
  using Name = std::function<QString(const QString&)>;
  QString summary(const QString& id, const Name& original = {}) const;
  QStringList tags;
  am::catalog::query::EditorValues choices;
  const TagKeys& projectedTags(const QString& id);
  void reloadValues();
  void reloadSources();
  void rememberSourceKind(const std::string& kind);
  std::vector<am::catalog::query::SourceHint> sources;
  std::function<void(std::stop_token)> beforeSourceRead;
  size_t changeCount(const QString& id) const {
    auto it = entries.constFind(id);
    return it == entries.cend() ? 0 : it->draft.batch.actions.size();
  }
  nlohmann::json definitions;
  bool waiting = false;
  bool saving() const { return pending != 0; }
 signals:
  void sourcesReady();
  void changed(QString id);
  void committed(QString id, const app::EditDraft& current);
  void progress();
 private:
  friend class MainWindow;
  friend class BulkController;
  bool dismissing = false;
  QList<am::metadata::Request> dismissals;
  void dismissNext();
  bool bulkPending(const std::string&) const;
  bool ownsBulkJob(const std::string& id) const { return targets.contains_job(id); }
  void setBulk(bool, app::BulkTargets = {});
  void completed(const std::string&, std::optional<std::uint64_t>);
  app::BulkTargets targets;
  bool drained() const { return !pending && !writing && queue.empty() && !dismissing && dismissals.empty(); }
  struct Entry {
    app::EditDraft draft, current;
    QString problem;
    std::vector<am::metadata::Outcome> outcomes;
  };
  MainWindow* window;
  QLabel* status;
  QList<QToolButton*> buttons;
  QMap<QString, Entry> entries;
  QHash<QString, TagKeys> projectedKeys;
  QStringList order, queue;
  QString active, selected;
  QElapsedTimer writeTime;
  int pending = 0, done = 0;
  bool loaded = false, closing = false, writing = false, releasing = false;
  QThreadPool storage, worker, hints;
  std::stop_source hintStop;
  void update(const QString& id = {});
  void save(const QString&);
  void enqueue(const QString&);
  void pump();
  void submit();
  void complete(am::Result<void>, app::EditDraft, std::vector<am::metadata::Outcome>);
  bool prompt(bool reopening);
};
