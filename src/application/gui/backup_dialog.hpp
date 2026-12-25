#pragma once

#include <QDialog>
#include <QTimer>

class MainWindow;
class QLabel;
class QLineEdit;
class QCheckBox;
class QPushButton;

class BackupDialog final : public QDialog {
  Q_OBJECT
 public:
  explicit BackupDialog(MainWindow*);
 private:
  MainWindow* window;
  QLineEdit* folder;
  QCheckBox *trash, *check;
  QLabel *space, *history, *reason;
  QPushButton* start;
  QTimer debounce;
  int revision = 0;
  bool valid = false;
  void validate();
  void refresh();
  void submit();
};
