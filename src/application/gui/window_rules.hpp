#pragma once

#include <QDialog>
#include <QToolButton>
#include <QDialogButtonBox>
#include <QPushButton>
#include <functional>

class QCheckBox;
class QFrame;
class QLabel;
class QVBoxLayout;
class QLineEdit;
class QPainter;

namespace rules {
bool highContrast();
void styleView(QWidget*);
// Fusion whose check boxes and radio buttons keep a visible outline on a dark background.
void useFusion();
bool usesFusion();
void refreshViews();
// A focus frame helps only while focus is moved from the keyboard. After a
// mouse click the selection already shows the place. One state for the program.
void trackFocus();
bool showFocus();
void drawFocus(QPainter*, const QRect&, const QColor&, int radius = 0);
QColor accent(const QPalette&);
struct ProgressColors { QColor fill, track; };
ProgressColors progressColors(const QPalette&, bool selected, bool alternate);
QColor warningColor(const QPalette&);
QColor errorColor(const QPalette&);
QColor successColor(const QPalette&);
QColor questionColor(const QPalette&);
// Fusion barely darkens a checked button in the dark theme. Paint it like a selected row.
class ToggleButton final : public QToolButton {
 public:
  using QToolButton::QToolButton;

 protected:
  void paintEvent(QPaintEvent*) override;
};
// Hypotheses in logical pixels. Content and screen geometry take precedence.
inline constexpr int questionWidth = 400, formWidth = 560, workWidth = 900;
inline constexpr int margin = 16, gap = 8;
void applySpacing(QLayout*, int inset = margin);
// Hypotheses in milliseconds. Instructions need more reading time.
inline constexpr int notificationMs = 5000, instructionMs = 15000;
QFrame* divider();
void addSection(QVBoxLayout*, const QString& title, const QString& hint = {});
QLabel* emptyHint(QWidget* viewport, const QString& message);
void displayPath(QLineEdit*);
void sizeToContents(QDialog&, int width = formWidth);
QString elideMiddle(const QString&, const QFont&, int width);

class Question final : public QDialog {
  Q_OBJECT
public:
  enum Default { Cancel, Primary, Alternative };
  Question(QWidget*, QString id, QString title, QString prompt, QStringList notes, QString action,
           QString cancel = {}, Default initial = Cancel, QString other = {});
  void addDetails(const QString& details);
  QCheckBox* addCheckBox(const QString& caption);
  void setNotes(const QStringList&);
  QString text() const;
  QPushButton *primary, *cancelButton, *alternative = nullptr;
  QDialogButtonBox* choices;
  QPushButton* defaultButton() const {
    if (primary && primary->isDefault()) return primary;
    return alternative && alternative->isDefault() ? alternative : cancelButton;
  }
private:
  QVBoxLayout* body;
};

bool ask(QWidget*, QString id, QString title, QString prompt, QString note, QString action,
         QString cancel = {});

class NameDialog final : public QDialog {
  Q_OBJECT
public:
  using Submit = std::function<void(QString)>;
  NameDialog(QWidget*, QString id, QString title, QString label, QString action, QString initial,
             QStringList taken, QString duplicate, bool block, bool saveUnchanged, Submit);
  void complete(const QString& error);
  void reject() override;
  static NameDialog* pending(QWidget*);
private:
  QLineEdit* input;
  QLabel* message;
  QPushButton* confirm;
  bool saving = false;
};
QString requestName(QWidget*, QString id, QString title, QString label, QString action,
                    QString initial, QStringList taken, QString duplicate,
                    NameDialog::Submit submit = {}, bool saveUnchanged = false);
}  // namespace rules
