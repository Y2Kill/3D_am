#include "window_rules.hpp"
#include <QCheckBox>

#include <QDir>
#include <QEvent>
#include <QLabel>
#include <QLineEdit>
#include <QScreen>
#include <QVBoxLayout>

namespace rules {
namespace {
void fullText(QWidget* widget, const QString& text) {
  widget->setToolTip("<qt>" + text.toHtmlEscaped().replace("\n", "<br>") + "</qt>");
  widget->setAccessibleDescription(text);
}

QLabel* line(const QString& value, bool bold = false) {
  auto* label = new QLabel;
  label->setTextFormat(Qt::PlainText);
  label->setWordWrap(true);
  label->setAlignment(Qt::AlignLeft | Qt::AlignTop);
  auto font = label->font();
  font.setBold(bold);
  label->setFont(font);
  label->setText(value);
  return label;
}

// Keep the actual path intact for editing, selection and copying.
class PathDisplay final : public QObject {
public:
  explicit PathDisplay(QLineEdit* field) : QObject(field), edit(field) {
    edit->installEventFilter(this);
    connect(edit, &QLineEdit::textChanged, this, [this] { update(); });
    update();
  }
private:
  QLineEdit* edit;
  QLabel* overlay = new QLabel(edit);
  void update() {
    auto path = QDir::toNativeSeparators(edit->text());
    fullText(edit, path);
    overlay->setAttribute(Qt::WA_TransparentForMouseEvents);
    overlay->setAutoFillBackground(true);
    overlay->setBackgroundRole(QPalette::Base);
    overlay->setForegroundRole(QPalette::Text);
    overlay->setTextFormat(Qt::PlainText);
    overlay->setGeometry(edit->rect().adjusted(1, 1, -1, -1));
    overlay->setMargin(2);
    overlay->setText(elideMiddle(path, edit->font(), overlay->width() - 4));
    overlay->setVisible(!edit->hasFocus() && !path.isEmpty());
  }
  bool eventFilter(QObject*, QEvent* event) override {
    switch (event->type()) {
      case QEvent::Resize: case QEvent::FontChange: case QEvent::FocusIn:
      case QEvent::FocusOut: case QEvent::Show: update(); break;
      default: break;
    }
    return false;
  }
};
}  // namespace

void displayPath(QLineEdit* edit) { new PathDisplay(edit); }
QString elideMiddle(const QString& text, const QFont& font, int width) {
  return QFontMetrics(font).elidedText(text, Qt::ElideMiddle, qMax(0, width));
}

void applySpacing(QLayout* layout, int inset) {
  layout->setContentsMargins(inset, inset, inset, inset);
  layout->setSpacing(gap);
}
void addSection(QVBoxLayout* layout, const QString& title, const QString& hint) {
  if (layout->count()) {
    layout->addSpacing(margin - gap);
    auto* separator = new QFrame;
    separator->setFrameShape(QFrame::HLine);
    separator->setForegroundRole(QPalette::Mid);
    layout->addWidget(separator);
    layout->addSpacing(margin - gap);
  }
  layout->addWidget(line(title, true));
  if (!hint.isEmpty()) layout->addWidget(line(hint));
}
QLabel* emptyHint(QWidget* viewport, const QString& message) {
  auto* hint = line(message);
  hint->setAlignment(Qt::AlignCenter);
  hint->setAttribute(Qt::WA_TransparentForMouseEvents);
  (new QVBoxLayout(viewport))->addWidget(hint);
  return hint;
}

void sizeToContents(QDialog& dialog, int width) {
  dialog.ensurePolished();
  auto* layout = dialog.layout();
  const auto screen = dialog.screen()->availableGeometry().size();
  width = qMin(screen.width(), qMax(width, layout->totalMinimumSize().width()));
  const int height = layout->hasHeightForWidth() ? layout->totalHeightForWidth(width) : dialog.sizeHint().height();
  dialog.resize(width, qMin(screen.height(), height));
}

Question::Question(QWidget* parent, QString id, QString title, QString prompt, QStringList notes,
                   QString action, QString cancel, Default initial, QString other) : QDialog(parent) {
  setObjectName(id);
  setWindowTitle(title);
  auto* layout = new QVBoxLayout(this);
  applySpacing(layout);
  body = new QVBoxLayout;
  applySpacing(body, 0);
  body->setAlignment(Qt::AlignTop);
  layout->addLayout(body);
  auto* heading = line(prompt, true);
  heading->setObjectName("questionText");
  body->addWidget(heading);
  choices = new QDialogButtonBox;
  layout->addWidget(choices);
  auto add = [this](const QString& caption, const char* name, QDialogButtonBox::ButtonRole role, int result) {
    auto* button = choices->addButton(caption, role);
    button->setObjectName(name);
    // Enter must press the focused button, not the initial choice.
    button->setAutoDefault(true);
    connect(button, &QPushButton::clicked, this, [this, result] { done(result); });
    return button;
  };
  primary = add(action, "questionAction", QDialogButtonBox::AcceptRole, 1);
  if (!other.isEmpty()) alternative = add(other, "questionOther", QDialogButtonBox::ActionRole, 2);
  cancelButton = add(cancel.isEmpty() ? tr("Cancel") : cancel, "questionCancel", QDialogButtonBox::RejectRole, 0);
  auto* selected = initial == Primary ? primary : initial == Alternative ? alternative : cancelButton;
  selected->setDefault(true);
  selected->setFocus();
  setNotes(notes);
}

QCheckBox* Question::addCheckBox(const QString& caption) {
  auto* check = new QCheckBox(caption, this);
  static_cast<QVBoxLayout*>(layout())->insertWidget(1, check);
  sizeToContents(*this, questionWidth);
  return check;
}

void Question::setNotes(const QStringList& notes) {
  while (body->count() > 1) delete body->itemAt(1)->widget();
  for (const auto& note : notes) if (!note.isEmpty()) body->addWidget(line(note));
  for (int i = 0; i < body->count(); ++i) {
    auto* label = qobject_cast<QLabel*>(body->itemAt(i)->widget());
    const auto full = label->property("original").isValid() ? label->property("original").toString() : label->text();
    label->setProperty("original", full);
    fullText(label, full);
    // Elide names, never the verb, quantities or warning following them.
    QString shown = full;
    int start = 0;
    while ((start = int(shown.indexOf(QChar(0x201c), start))) >= 0) {
      const auto end = shown.indexOf(QChar(0x201d), ++start);
      if (end < 0) break;
      auto name = elideMiddle(shown.mid(start, end - start), label->font(), questionWidth - 4 * margin);
      shown.replace(start, end - start, name);
      start += int(name.size()) + 1;
    }
    label->setText(shown);
    label->setAccessibleName(full);
  }
  // Long captions on a small screen go below each other instead of being cut.
  choices->setOrientation(Qt::Horizontal);
  if (choices->sizeHint().width() + 2 * margin > screen()->availableGeometry().width())
    choices->setOrientation(Qt::Vertical);
  sizeToContents(*this, questionWidth);
}

QString Question::text() const {
  QStringList lines;
  for (int i = 0; i < body->count(); ++i) lines << body->itemAt(i)->widget()->accessibleName();
  return lines.join('\n');
}

bool ask(QWidget* parent, QString id, QString title, QString prompt, QString note, QString action, QString cancel) {
  Question dialog(parent, id, title, prompt, {note}, action, cancel);
  return dialog.exec() == QDialog::Accepted;
}

NameDialog::NameDialog(QWidget* parent, QString id, QString title, QString label, QString action,
                       QString initial, QStringList taken, QString duplicate, bool block,
                       bool saveUnchanged, Submit submit) : QDialog(parent) {
  setObjectName(id);
  setWindowTitle(title);
  auto* layout = new QVBoxLayout(this);
  applySpacing(layout);
  input = new QLineEdit(initial);
  input->setObjectName("nameInput");
  input->setAccessibleName(label);
  layout->addWidget(line(label));
  layout->addWidget(input);
  message = line({});
  message->setObjectName("nameMessage");
  layout->addWidget(message);
  auto* buttons = new QDialogButtonBox(QDialogButtonBox::Cancel);
  confirm = buttons->addButton(action, QDialogButtonBox::AcceptRole);
  confirm->setObjectName("nameAction");
  layout->addWidget(buttons);
  // The dialog only remembers a default button that already belongs to it.
  confirm->setDefault(true);
  auto validate = [this, taken, duplicate, block] {
    auto name = input->text().trimmed();
    const bool used = taken.contains(name);
    message->setText(name.isEmpty() ? tr("Enter a name.") : used ? duplicate : QString());
    confirm->setEnabled(!name.isEmpty() && !(used && block));
    sizeToContents(*this);
  };
  connect(input, &QLineEdit::textChanged, this, validate);
  connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
  connect(confirm, &QPushButton::clicked, this, [this, initial, saveUnchanged, submit] {
    const auto value = input->text().trimmed();
    if (!saveUnchanged && value == initial.trimmed()) return reject();
    if (!submit) return accept();
    saving = true;
    setEnabled(false);
    submit(value);
  });
  validate();
  input->selectAll();
  input->setFocus();
}
NameDialog* NameDialog::pending(QWidget* parent) {
  for (auto* dialog : parent->findChildren<NameDialog*>(Qt::FindDirectChildrenOnly))
    if (dialog->saving) return dialog;
  return nullptr;
}
void NameDialog::complete(const QString& error) {
  saving = false;
  setEnabled(true);
  if (error.isEmpty()) return accept();
  message->setText(error);
  sizeToContents(*this);
  input->setFocus();
}
void NameDialog::reject() { if (!saving) QDialog::reject(); }

QString requestName(QWidget* parent, QString id, QString title, QString label, QString action,
                    QString initial, QStringList taken, QString duplicate,
                    NameDialog::Submit submit, bool saveUnchanged) {
  NameDialog dialog(parent, id, title, label, action, initial, taken, duplicate, !submit, saveUnchanged, submit);
  if (!dialog.exec()) return {};
  return dialog.findChild<QLineEdit*>("nameInput")->text().trimmed();
}
}  // namespace rules
