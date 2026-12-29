#pragma once
#include "am/services/import/draft.hpp"
#include <QPointer>
#include <QSet>
#include <QWidget>
#include <map>
#include <set>
#include <unordered_map>
class ImportDialog;
class QTreeWidget;
class QTreeWidgetItem;
class QLineEdit;
class QLabel;
class QPushButton;
class QTabWidget;
class QComboBox;
class QPlainTextEdit;

// A read-only projection of one inventory. File records stay in the draft.
// Only folders and asset boundaries occupy rows in the source tree.
struct ImportIndex {
  using Json = am::import::PlanJson;
  struct Node {
    const Json* source = nullptr;
    std::string parent;
    quint64 bytes = 0, files = 0;
  };
  std::unordered_map<std::string, Node> nodes;
  std::vector<std::string> folders;
  std::map<std::string, QString> library;
  QStringList unreadable;
  void build(const am::import::ImportDraft&);
  void lookup(const am::import::ImportDraft&, const std::filesystem::path&, std::stop_token);
};

class ImportReview final : public QWidget {
  Q_OBJECT
 public:
  using Json = am::import::PlanJson;
  using Draft = am::import::ImportDraft;
  explicit ImportReview(ImportDialog*);
  void reset(Draft, ImportIndex);
  void clearPlan();
  int remaining() const;
  bool busy() const { return editing; }

 signals:
  void idle();
 private:
  enum Filter { All, Ready, Ask, Skip, Submitted };
  struct Run {
    QString job, status, asset;
  };
  std::map<std::string, Run> submitted;
  std::set<std::string> fresh, beforeEdit;
  QPushButton *launch, *showImported, *showJobs;
  QLabel* left;
  QSet<QString> imported;
  void queue();
  void refreshJobs();
  void updateRunButton();
  bool locked(QTreeWidgetItem*) const;
  struct Row {
    const Json* candidate = nullptr;
    QTreeWidgetItem* item = nullptr;
    QString node, reason;
    quint64 files = 0, bytes = 0;
    bool exact = false, blocked = false;
    Filter filter = All;
  };
  ImportDialog* dialog;
  std::optional<Draft> draft;
  ImportIndex index;
  std::map<std::string, Row> rows;
  std::map<std::string, const Json*> archives;
  QTreeWidget *tree, *contents, *matches;
  QTabWidget* tabs;
  QLineEdit* title;
  QLabel *overview, *pending, *incomplete;
  QPlainTextEdit *issues, *suggestions;
  QComboBox *boundary, *encoding;
  QPushButton *apply, *undo, *skipExact, *accept, *skip, *confirm, *choose, *include, *exclude, *expand;
  QPushButton* stats[4];
  QLabel* total;
  enum class SizeOrder { plan, descending, ascending };
  SizeOrder order = SizeOrder::plan;
  void sortSources();
  QString editNote;
  Filter filter = All;
  bool editing = false, canUndo = false;
  quint64 editSerial = 0;
  QPointer<QWidget> focused;
  void hold();
  void restoreFocus();
  void indexArchives();
  void rebuild();
  void filterRows();
  void details();
  void files();
  void updateEntry();
  void entry(am::import::EntryEdit);
  void decide(bool confirmOnly, am::import::DraftAction);
  void regroup();
  void saveTitle();
  void edit(std::function<am::Result<void>(Draft&)> operation, bool reversing = false, std::vector<std::string> resolved = {});
  std::vector<std::string> selected() const;
  std::string current() const;
  QString reason(const am::import::BoundaryDetail&) const;
  QString problem(const Json&) const;
};
