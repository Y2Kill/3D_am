#pragma once

#include "am/services/backup/preview.hpp"
#include <QDialog>
#include <QSet>
#include <QHash>
#include <QThreadPool>
#include <QTimer>

class MainWindow;
class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QProgressBar;
class QRadioButton;
class QStackedWidget;
class QTreeWidget;
class QVBoxLayout;

class RestoreDialog final : public QDialog {
  Q_OBJECT
 public:
  explicit RestoreDialog(MainWindow*);
  ~RestoreDialog() override;
  bool closeForWindow();
 private:
  using Json = am::backup::Json;
  using Result = am::Result<am::backup::Outcome>;
  using Review = am::backup::RestoreReview;
  using Work = std::function<Result(const am::backup::CommonOptions&, Review&)>;
  enum Page { Folder, Choose, Plan, Finish };
  MainWindow* window;
  QStackedWidget* pages;
  QLabel *heading, *info, *status, *summary, *receipt, *access;
  QLineEdit *source, *destination;
  QComboBox *level, *policy, *possibleFolders;
  QWidget *folderNotice, *damageBox;
  QLabel* damageText;
  QPushButton* showDamage;
  void showDamageSummary();
  QRadioButton *fresh, *selected;
  QTreeWidget *damageList, *issues, *assets, *planRows, *results;
  QCheckBox *withoutUserdata, *userdata, *partial, *skip, *replace, *foreign;
  QPushButton *copyLosses, *next, *back, *cancel, *verifyButton, *recalculate, *selectTrash;
  QProgressBar* progress;
  QWidget *newPanel, *selectionPanel;
  QTimer debounce;
  QThreadPool worker;
  std::optional<std::stop_source> operation;
  bool verified = false, stale = false, closeAfter = false, quitAfter = false;
  Json copy, titles;
  QHash<QString, QString> damaged;
  QStringList losses;
  bool canApply = false;
  QString reason(const Json&) const;
  void markDamaged(const Json&);
  Review review;
  QSet<QString> restored, trashed;
  QVBoxLayout* page();
  QLineEdit* pathField(QVBoxLayout*, QString label, QString name);
  void go(Page);
  void refresh();
  void advance();
  void inspect();
  void verify();
  void runRestore(bool writing);
  void showPlan(const Json&, bool changed);
  void showResult(const am::backup::Outcome&);
  void launch(Work, std::function<void(const am::backup::Outcome&)>);
  QString name(const std::string&) const;
  bool confirmStop();
  void reject() override;
};
