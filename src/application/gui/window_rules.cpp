#include "window_rules.hpp"
#include "palette.hpp"
#include <QAbstractItemView>
#include <QApplication>
#include <QHeaderView>
#include <QTableView>
#include <QTreeView>
#include <QClipboard>
#include <QPlainTextEdit>
#include <QStyleHints>
#include <QProxyStyle>
#include <QPainter>
#include <QPointer>
#include <QStyleOptionViewItem>
#if QT_VERSION >= QT_VERSION_CHECK(6, 10, 0)
#include <QAccessibilityHints>
#endif
#include <QCheckBox>

#include <QDir>
#include <QEvent>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QScreen>
#include <QVBoxLayout>

namespace rules {
bool highContrast() {
#if QT_VERSION >= QT_VERSION_CHECK(6, 10, 0)
  return QApplication::styleHints()->accessibility()->contrastPreference() == Qt::ContrastPreference::HighContrast;
#else
  return false;
#endif
}

namespace {
QColor stateColor(const QPalette& p, QColor light, QColor dark) {
  if (highContrast()) return p.text().color();
  return p.base().color().lightness() < 128 ? dark : light;
}
}  // namespace
QColor warningColor(const QPalette& p) { return stateColor(p, QColor(138, 75, 0), QColor(255, 182, 92)); }
QColor errorColor(const QPalette& p) { return stateColor(p, QColor(176, 32, 32), QColor(255, 150, 140)); }
QColor successColor(const QPalette& p) { return stateColor(p, QColor(20, 104, 48), QColor(129, 210, 140)); }
QColor questionColor(const QPalette& p) { return stateColor(p, QColor(0, 84, 153), QColor(130, 195, 255)); }

namespace {
bool keyboard = false;
class FocusTracker final : public QObject {
 public:
  using QObject::QObject;

 private:
  bool eventFilter(QObject*, QEvent* event) override {
    switch (event->type()) {
      case QEvent::KeyPress: case QEvent::ShortcutOverride:
        // Shortcuts never arrive as a key press.
        switch (static_cast<QKeyEvent*>(event)->key()) {
          case Qt::Key_Tab: case Qt::Key_Backtab: case Qt::Key_F6:
          case Qt::Key_Left: case Qt::Key_Right: case Qt::Key_Up: case Qt::Key_Down:
          case Qt::Key_Home: case Qt::Key_End: case Qt::Key_PageUp: case Qt::Key_PageDown:
            set(true); break;
          default: break;
        }
        break;
      case QEvent::FocusIn: {
        const auto reason = static_cast<QFocusEvent*>(event)->reason();
        if (reason == Qt::TabFocusReason || reason == Qt::BacktabFocusReason || reason == Qt::ShortcutFocusReason)
          set(true);
        break;
      }
      case QEvent::MouseButtonPress: case QEvent::MouseButtonDblClick: case QEvent::TouchBegin: set(false); break;
      default: break;
    }
    return false;
  }
  static void set(bool on) {
    if (keyboard == on) return;
    keyboard = on;
    auto* focus = QApplication::focusWidget();
    if (!focus) return;
    focus->update();
    if (auto* view = qobject_cast<QAbstractItemView*>(focus)) view->viewport()->update();
  }
};
class OutlineStyle final : public QProxyStyle {
 public:
  OutlineStyle() : QProxyStyle(QStringLiteral("fusion")) {}
  void drawPrimitive(PrimitiveElement element, const QStyleOption* option, QPainter* painter,
                     const QWidget* widget) const override {
    QProxyStyle::drawPrimitive(element, option, painter, widget);
    if (element != PE_IndicatorCheckBox && element != PE_IndicatorRadioButton) return;
    // Decide by the real background: the reported color scheme can be unknown.
    if (option->palette.window().color().lightness() >= 128) return;
    // Fusion already draws a visible outline for the keyboard focus.
    if ((option->state & State_HasFocus) && (option->state & State_KeyboardFocusChange)) return;
    // Menus do not pass the enabled state of an entry to its box.
    const bool enabled = (option->state & State_Enabled) || qobject_cast<const QMenu*>(widget);
    const auto group = enabled ? QPalette::Active : QPalette::Disabled;
    const auto ink = option->palette.color(group, QPalette::WindowText);
    const auto paper = option->palette.color(group, QPalette::Window);
    const auto blend = [](int a, int b) { return (a * 60 + b * 40) / 100; };
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing);
    painter->setBrush(Qt::NoBrush);
    painter->setPen(QColor(blend(ink.red(), paper.red()), blend(ink.green(), paper.green()),
                           blend(ink.blue(), paper.blue())));
    const auto box = QRectF(option->rect).adjusted(.5, .5, -.5, -.5);
    if (element == PE_IndicatorCheckBox) painter->drawRect(box);
    else painter->drawEllipse(box);
    painter->restore();
  }
};
// Native tree selection can use a themed bitmap regardless of Highlight.
// Use the palette-aware item painter and keep the focus outline independent.
class ItemStyle final : public QProxyStyle {
 public:
  ItemStyle() : QProxyStyle(QStringLiteral("fusion")) {}
  void drawControl(ControlElement element, const QStyleOption* option, QPainter* painter,
                   const QWidget* widget) const override {
    const auto* item = qstyleoption_cast<const QStyleOptionViewItem*>(option);
    if (element != CE_ItemViewItem || !item)
      return QProxyStyle::drawControl(element, option, painter, widget);
    auto copy = *item;
    copy.state &= ~State_HasFocus;
    if ((copy.state & State_Selected) && !copy.icon.isNull()) {
      // Selected pixmaps may have been tinted for a saturated background.
      copy.icon = QIcon(item->icon.pixmap(copy.decorationSize, painter->device()->devicePixelRatioF()));
    }
    QProxyStyle::drawControl(element, &copy, painter, widget);
    if ((item->state & State_HasFocus) && showFocus())
      drawFocus(painter, item->rect.adjusted(1, 1, -2, -2), item->palette.accent().color());
  }
};
// Soft selection shared by lists and checked buttons.
QPalette selectionColors() {
  auto colors = QApplication::palette();
  for (auto group : {QPalette::Active, QPalette::Inactive}) {
    const bool dark = colors.color(group, QPalette::Base).lightness() < 128;
    colors.setColor(group, QPalette::Highlight, dark ? QColor(31,61,82) : QColor(211,232,247));
    colors.setColor(group, QPalette::HighlightedText, colors.color(group, QPalette::Text));
    colors.setCurrentColorGroup(group);
    colors.setColor(group, QPalette::Accent, accent(colors));
  }
  colors.setCurrentColorGroup(QApplication::palette().currentColorGroup());
  return colors;
}
}  // namespace

QColor accent(const QPalette& colors) {
  if (highContrast()) return colors.highlight().color();
  return colors.base().color().lightness() < 128 ? QColor(98,185,247) : QColor(17,102,164);
}
ProgressColors progressColors(const QPalette& colors, bool selected, bool alternate) {
  const auto fill = selected ? colors.highlightedText().color() : colors.accent().color();
  const auto paper = colors.color(selected ? QPalette::Highlight : alternate ? QPalette::AlternateBase : QPalette::Base);
  // A slight tint makes the unfilled length visible without competing with the fill.
  for (int weight = 18; weight > 0; --weight) {
    auto blend = [weight](int a, int b) { return (a * (100 - weight) + b * weight) / 100; };
    const QColor track(blend(paper.red(), fill.red()), blend(paper.green(), fill.green()), blend(paper.blue(), fill.blue()));
    if (contrastRatio(track, fill) >= 3) return {fill, track};
  }
  return {fill, paper};
}

void trackFocus() {
  static QPointer<FocusTracker> tracker;
  if (tracker) return;
  tracker = new FocusTracker(qApp);
  qApp->installEventFilter(tracker);
}
void useFusion() { if (!usesFusion()) QApplication::setStyle(new OutlineStyle); }
bool usesFusion() { return dynamic_cast<OutlineStyle*>(QApplication::style()); }
bool showFocus() { return keyboard || highContrast(); }
void drawFocus(QPainter* painter, const QRect& rect, const QColor& color, int radius) {
  painter->save();
  painter->setPen(QPen(color, 1));
  painter->setBrush(Qt::NoBrush);
  if (radius) painter->drawRoundedRect(rect, radius, radius);
  else painter->drawRect(rect);
  painter->restore();
}

void styleView(QWidget* widget) {
  auto* view = qobject_cast<QAbstractItemView*>(widget);
  if (!view || qobject_cast<QHeaderView*>(view) || view->window()->windowType() == Qt::Popup) return;
  QHeaderView* header = nullptr;
  if (auto* table = qobject_cast<QTableView*>(view)) header = table->horizontalHeader();
  if (auto* tree = qobject_cast<QTreeView*>(view)) header = tree->header();
  if (header) {
    header->setDefaultAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    header->setHighlightSections(false);
  }
  auto* current = dynamic_cast<ItemStyle*>(view->style());
  if (highContrast()) {
    if (current) {
      view->setStyle(nullptr);
      current->deleteLater();
      view->setPalette({});
    }
    return;
  }
  // CardDelegate paints the entire item, including selection and keyboard
  // focus. Leave its viewport and scrollbars on the platform style.
  if (!current && !view->testAttribute(Qt::WA_SetStyle) && view->objectName() != "cards") {
    auto* style = new ItemStyle;
    style->setParent(view);
    view->setStyle(style);
  }
  auto colors = selectionColors();
  if (view->alternatingRowColors()) {
    for (auto group : {QPalette::Active, QPalette::Inactive, QPalette::Disabled}) {
      const auto base = colors.color(group, QPalette::Base);
      const int gray = qGray(base.rgb());
      // Hypothesis: one quiet step from Base, independent of the system tint.
      const int level = gray + (gray < 128 ? 10 : -10);
      colors.setColor(group, QPalette::AlternateBase, QColor(level, level, level));
    }
  }
  view->setPalette(colors);
}

void ToggleButton::paintEvent(QPaintEvent* event) {
  if (!isChecked() || highContrast()) return QToolButton::paintEvent(event);
  auto colors = selectionColors();
  colors.setCurrentColorGroup(!isEnabled() ? QPalette::Disabled : isActiveWindow() ? QPalette::Active
                                                                                   : QPalette::Inactive);
  QPainter p(this);
  p.setRenderHint(QPainter::Antialiasing);
  p.setBrush(isEnabled() ? colors.highlight() : colors.button());
  p.setPen(isEnabled() ? colors.accent().color() : colors.mid().color());
  p.drawRoundedRect(QRectF(rect()).adjusted(.5, .5, -.5, -.5), 3, 3);
  if (hasFocus() && showFocus()) drawFocus(&p, rect().adjusted(3, 3, -4, -4), colors.accent().color());
  p.setPen(colors.text().color());
  auto area = rect();
  if (toolButtonStyle() == Qt::ToolButtonTextBesideIcon && !icon().isNull()) {
    const int gapWidth = iconSize().width() + gap;
    const int width = fontMetrics().size(Qt::TextShowMnemonic, text()).width() + gapWidth;
    area.setLeft((area.width() - width) / 2);
    area.setWidth(width);
    icon().paint(&p, QRect(area.topLeft(), QSize(iconSize().width(), height())), Qt::AlignCenter,
                 isEnabled() ? QIcon::Normal : QIcon::Disabled);
    area.adjust(gapWidth, 0, 0, 0);
  }
  p.drawText(area, Qt::AlignCenter | Qt::TextShowMnemonic, text());
}

void refreshViews() {
  for (auto* w : QApplication::allWidgets())
    if (w->testAttribute(Qt::WA_WState_Polished)) styleView(w);
}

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
QFrame* divider() {
  auto* separator = new QFrame;
  separator->setFrameShape(QFrame::HLine);
  separator->setForegroundRole(QPalette::Mid);
  return separator;
}

void addSection(QVBoxLayout* layout, const QString& title, const QString& hint) {
  if (layout->count()) {
    layout->addSpacing(margin - gap);
    layout->addWidget(divider());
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
  primary = action.isEmpty() ? nullptr : add(action, "questionAction", QDialogButtonBox::AcceptRole, 1);
  if (!other.isEmpty()) alternative = add(other, "questionOther", QDialogButtonBox::ActionRole, 2);
  cancelButton = add(cancel.isEmpty() ? tr("Cancel") : cancel, "questionCancel", QDialogButtonBox::RejectRole, 0);
  auto* selected = initial == Primary && primary ? primary :
                   initial == Alternative && alternative ? alternative : cancelButton;
  selected->setDefault(true);
  selected->setFocus();
  setNotes(notes);
}

void Question::addDetails(const QString& details) {
  auto* view = new QPlainTextEdit;
  view->setReadOnly(true);
  view->setAccessibleName(tr("Details"));
  view->setPlainText(details);
  static_cast<QVBoxLayout*>(layout())->insertWidget(1, view);
  auto* copy = choices->addButton(tr("Copy"), QDialogButtonBox::ActionRole);
  copy->setAutoDefault(false);
  connect(copy, &QPushButton::clicked, this, [view, copy] {
    QApplication::clipboard()->setText(view->toPlainText());
    copy->setText(tr("Copied"));
  });
  sizeToContents(*this, formWidth);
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
