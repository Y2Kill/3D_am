#pragma once

#include "am/application/window_bulk.hpp"
#include "am/services/catalog/query.hpp"
#include <QDialog>
#include <QMap>
#include <QSet>

class MainWindow;
class QTabBar;
class QTreeView;
class QStandardItemModel;
class QSortFilterProxyModel;
class QComboBox;
class QLineEdit;
class QCheckBox;
class QPushButton;
class QLabel;
class QVBoxLayout;
class QBoxLayout;
class QListWidget;
class QScrollArea;
class QMenu;

QString fieldTypeLabel(const QString& code);

class TagManager final : public QDialog {
  Q_OBJECT
 public:
  explicit TagManager(MainWindow*);
  void reveal(const std::string& tag, const std::vector<std::string>& path);
  void reload();

 private:
  using Filter = am::catalog::query::ManagerFilter;
  using Assets = am::catalog::query::ManagerAssets;
  using Json = am::metadata::Json;
  using Request = am::metadata::Request;
  MainWindow* window;
  QTabBar* tabs;
  QLineEdit* search;
  QComboBox *filter, *mainTag;
  QBoxLayout* controls;
  QScrollArea* scroll;
  QLabel* empty;
  QMap<QString, QMenu*> menus;
  QStringList commands;
  bool eventFilter(QObject*, QEvent*) override;
  void resizeEvent(QResizeEvent*) override;
  void arrange();
  void contextMenu(QWidget*, QPoint);
  void actionGroup(QStringList, QStringList = {});
  QPushButton* more(QBoxLayout*, const QString&);
  QString writeError() const;
  bool validSelection(const QSet<QString>&) const;
  QTreeView* tree;
  QStandardItemModel* model;
  QSortFilterProxyModel* proxy;
  QLabel *notice, *detail, *owners, *hidden;
  QWidget *actions, *tagActions, *categoryActions = nullptr, *fieldActions = nullptr;
  QMap<QString, QPushButton*> buttons;
  am::catalog::query::ManagerValues values;
  std::stop_source loading, counting, selecting;
  bool ready = false, writing = false, selectingAssets = false;
  QString requested;
  QSet<QString> selected;
  void populate();
  void revealRequested();
  void selection();
  void updateActions();
  void message(const QString&);
  bool writable() const;
  void edit(Request, std::function<void()> saved = {}, std::function<void(QString)> complete = {});
  void lookup(std::vector<Filter>, std::function<void(std::vector<Assets>)>);
  void plan(am::application::WindowBulk, Filter, std::function<void()> back = {});
  QPushButton* button(QBoxLayout*, QString name, QString text, std::function<void()> clicked);
  QListWidget* options;
  QLabel *optionsTitle, *propagation;
  QWidget* createFields();
  std::string suggestPropagation;
  am::catalog::query::Json currentField() const;
  void defineField();
  void fieldPlan(bool clear);
  void changeOption(bool deprecate);
  void updateField(am::catalog::query::Json, std::function<void(QString)> complete = {});
  QWidget* createCategories();
  std::vector<std::string> currentPath() const;
  QWidget* categoryFiles;
  QLabel* noAssets;
  enum class PathMode { Add, Edit, Move };
  void editPath(PathMode, std::vector<std::string> initial = {});
  QWidget* createTags();
  std::vector<std::string> tagKeys(bool omitMain = false) const;
  void replaceTags(bool unify, QString initial = {}, bool keepLink = true);
  void replacePlan(bool unify, std::vector<std::string> keys, std::string to, bool link);
  void addTag();
  void unlinkTag();
};
