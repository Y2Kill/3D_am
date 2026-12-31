#pragma once
#include "session.hpp"
#include <QThreadPool>
#include <QTimer>
#include <QWidget>
#include <nlohmann/json.hpp>
#include <stop_token>
#include <functional>
#include <QSet>
#include <QMap>

class Catalog;
class MainWindow;
class QToolButton;
class QLineEdit;
class QCompleter;
class QComboBox;
class QLabel;
class QTreeWidget;
class QTreeWidgetItem;
class QStringListModel;
class QHBoxLayout;
class QScrollArea;

namespace search {
using Json = nlohmann::json;
QString display(const Json&);
QString expression(const Json& query);
std::optional<Json> build(QWidget*, const Json&, std::function<void(const QString&)> report = {});
}  // namespace search

class Search final : public QWidget {
  Q_OBJECT
 public:
  using Json = search::Json;
  Search(Catalog*, MainWindow*, bool);
  ~Search() override;
  void bind();
  QSize minimumSizeHint() const override;
  void showSize(bool rows, const QString& label, bool hidden);
  void open(QString path, QString library);
  void libraryNodes();
  void membership();
  void resume(Json, QString);
  QComboBox* scope;
  QLabel* skipped;
  QToolButton* includeReady;
  void refreshIndex();
  void finishWrite();
  void showTag(const std::string& key);
  void showDamaged();
  void showScope(bool trash);
  void sort(QString key, QString dir);
  void restore(const app::Workspace&);
  void capture(app::Workspace&) const;
  void execute(std::string_view);
  bool enabled(std::string_view) const;
  QTreeWidget* tree;
  QLabel *formats, *progress;
  QToolButton* retry;
  QLineEdit* edit;
  Json query;
  bool needsReview() const;
  bool invalidQuery() const;
  bool pendingText() const { return delay.isActive(); }
  bool counting = false;
  bool navigationReady = false;
  void activate(QTreeWidgetItem*, bool);
 signals:
  void facetsReady();
  void availabilityChanged();

 private:
  Catalog* catalog;
  MainWindow* window;
  bool safe, writing = false, outdated = false, attempted = false, explicitSort = false;
  QString root, library;
  QThreadPool pool;
  std::stop_source facetStop, navigationStop, countStop;
  QTimer delay;
  QLabel *error, *writeError;
  QWidget* panel;
  QScrollArea* tokens;
  QToolButton *order, *clearAll;
  QList<QToolButton*> chips;
  QHBoxLayout *searchLine, *viewControls, *ordering;
  QToolButton *cardsButton, *tableButton, *sizes;
  QAction *moreFilters, *moreSave;
  bool eventFilter(QObject*, QEvent*) override;
  bool hasTerms = false, focusLibrary = false;
  void arrangeFilters();
  QToolButton *toggle, *builder, *save, *compact;
  void resizeEvent(QResizeEvent*) override;
  QMap<QString, QToolButton*> buttons;
  QStringListModel* suggestions;
  QCompleter* complete;
  QMap<QString, QString> completions;
  QMap<QString, QString> collections;
  QSet<QString> expanded;
  Json vocabulary;
  Json panelGroups = Json::object();
  int completionSuffix = 0;
  void apply(Json, bool rewrite = true, Json groups = Json::object());
  void submit();
  void invalidInput(const am::Error& problem, int position = -1);
  void suggest();
  void showQuery();
  // One read takes every menu from a single snapshot. It is slower, but it
  // cannot be invalidated by writes between partial answers.
  void facets(bool singleRead = false);
  bool singleFacetRead = false;
  bool waitingForPage = false;
  std::size_t facetReaders = 0;
  std::string facetSnapshot;
  void resetFacets();
  void startFacets();
  void showFacet(const Json&);
  void cycle(Json);
  void navigate();
  void populate(const Json&);
  void countExpanded();
  void highlight();
  void formatState(bool);
  void write(std::string action, std::string id = {}, Json args = Json::object());
  void failure(QString, const std::string& id = {});
  template <class Work, class Done>
  void read(QString, std::stop_token, Work, Done);
};
