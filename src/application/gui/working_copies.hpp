#pragma once
#include "am/application/open_copy.hpp"
#include "applications.hpp"
#include <QPointer>
#include <QSet>

class Inspector;
class FileDrag;
class QMenu;
class MainWindow;
class WorkingCopies final : public QObject {
  Q_OBJECT
 public:
  explicit WorkingCopies(MainWindow*);
  void stop();
  void scan(QString asset = {}, QString library = {});
  void jobsChanged();
  void showStatus(Inspector*);
  void showSummary(programs::Page*, QPushButton*);
  void menu(Inspector*, QMenu*, QString file);
  void open(Inspector*, QString file, QString program = {});
  void check(Inspector*);
  bool available(Inspector*, bool file) const;
 signals:
  void refreshed();
 private:
  friend class FileDrag;
  QPointer<FileDrag> dragging;
  using Copy = am::application::copies::Copy;
  using FileInfo = am::application::copies::File;
  using Return = am::application::copies::Return;
  struct State {
    Copy copy;
    bool uncertain = false;
    QString error;
  };
  struct Request {
    QString library, root, asset, file, original, program, id;
    std::string sha;
    quint64 epoch;
  };
  void issue(Request, bool warned = false, QString warningHash = {});
  void confirm(QWidget*, Copy, FileInfo, QString action, QString title = {});
  void submit(QWidget*, Return, QString title, QString asset);
  void refreshSummary(programs::Page*, QPushButton*);
  void rescan(bool startup, QString asset, QString library);
  bool canClear(const State&) const;
  QString pendingText(const State&) const;
  static QWidget* reference(QString label, QString value);
  bool current(quint64) const;
  QString programName(const Copy&) const;
  MainWindow* w;
  am::application::copies::Options options;
  std::stop_source cancel;
  bool scanning = false, again = false;
  QList<QPair<QString,QString>> checks;
  QList<State> states;
  QSet<QString> hidden, busy;
  QMap<QString,QString> temporary;
};
