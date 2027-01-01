#pragma once

#include <QDialog>
#include <QTimer>
#include <cstdint>

class MainWindow;
class QLabel;
class QLineEdit;
class QCheckBox;
class QPushButton;
class QComboBox;
class QSpinBox;

class BackupDialog final : public QDialog {
  Q_OBJECT
 public:
  explicit BackupDialog(MainWindow*);
 private:
  MainWindow* window;
  QLineEdit* folder;
  QCheckBox *trash, *check, *automatic;
  QLabel *scheduleHint, *unsaved, *lastProblem;
  QWidget* held;
  std::int64_t seconds() const;
  QLabel *space, *history, *reason;
  QPushButton *start, *saveSchedule, *resume, *cancelJob;
  QComboBox* units;
  QSpinBox* interval;
  QLabel* delay;
  QString paused;
  void save();
  void remember(const std::string& path);
  QTimer debounce;
  int revision = 0;
  bool valid = false;
  void validate();
  void refresh();
  void submit();
};
