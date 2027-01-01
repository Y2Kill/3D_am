#pragma once
#include "application_search.hpp"
#include "application_launch.hpp"
#include "session.hpp"
#include <QDialog>
#include <QThreadPool>

class QCheckBox;
class QVBoxLayout;
class QLabel;
class QTreeWidget;
class QTreeWidgetItem;
class QTableWidget;
class QPushButton;
class MainWindow;

namespace programs {
struct Hooks {
  Search search{};
  std::function<QString()> browse{};
  SystemOpen system{};
};
app::Program assign(app::Applications&, const Match&, bool main);

class Picker final : public QDialog {
  Q_OBJECT
 public:
  Picker(QWidget*, const Hooks&, QString type = {}, bool writable = true);
  ~Picker() override;
  QList<Match> selected() const;
  bool remember() const;
 private:
  void populate(QList<Match>);
  QTableWidget* table;
  QLabel* status;
  QPushButton* acceptButton;
  QCheckBox* always = nullptr;
  QString type;
  QList<Match> found;
  QStringList columns;
  std::stop_source cancel;
};

class Types final : public QDialog {
  Q_OBJECT
 public:
  Types(QWidget*, const app::Applications&, const std::string&);
  void apply(app::Applications&, const std::string&);
 private:
  bool eventFilter(QObject*, QEvent*) override;
  std::function<void(QTreeWidgetItem*)> replace;
  QTreeWidget* list;
};

class Page final : public QWidget {
  Q_OBJECT
 public:
  Page(MainWindow*, bool editable);
  app::Applications data;
  QLabel* usage;
  QVBoxLayout* summary;
 signals:
  void changed();
 private:
  void refresh(int index);
  MainWindow* window;
  QTreeWidget* table;
  QPushButton *remove, *types;
  bool editable;
};
}  // namespace programs
