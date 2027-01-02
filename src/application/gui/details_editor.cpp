#include "icons.hpp"
#include "edit_form.hpp"
#include "inspector.hpp"
#include "window_rules.hpp"
#include "am/services/model_axis.hpp"
#include "file_actions.hpp"
#include "source_input.hpp"
#include "separate_window.hpp"
#include "asset_model.hpp"
#include "catalog.hpp"
#include "bulk_controller.hpp"
#include "draft_queue.hpp"
#include <QMenu>
#include <QMouseEvent>
#include "window.hpp"
#include "am/foundation/tag_key.hpp"
#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QCheckBox>
#include <QComboBox>
#include <QDateEdit>
#include <QDesktopServices>
#include <QDockWidget>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QCompleter>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QScrollArea>
#include <QScrollBar>
#include <QToolButton>
#include <QTimer>
#include <QUrl>
#include <QStyle>
#include <QStylePainter>
#include <QStyleOptionButton>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <map>
#include <memory>
#include <set>
#include <utility>

namespace {
using J = nlohmann::json;
using Request = am::metadata::Request;
using Values = am::catalog::query::EditorValues;
using Send = std::function<QString(Request)>;
QString q(const std::string& s) { return QString::fromStdString(s); }
QString display(const J& v) {
  if (v.is_null()) return {};
  return q(v.is_string() ? v.get<std::string>() : v.dump());
}
QString pathText(const J& path) {
  QStringList parts;
  for (const auto& part : path) parts << display(part);
  return parts.join(" / ");
}
QLabel* label(QString s) {
  auto* l = new QLabel;
  l->setTextFormat(Qt::PlainText);
  l->setWordWrap(true);
  l->setText(s);
  return l;
}
QPushButton* button(QString title, QString id, std::function<void()> act) {
  auto* b = new QPushButton(title);
  b->setObjectName(id);
  b->setAccessibleName(title);
  QObject::connect(b, &QPushButton::clicked, b, std::move(act));
  return b;
}
// Reserve editor keys before window shortcuts (in particular, Delete on a
// chip). Modified keystrokes such as Shift+Return remain with the control.
class EditorKey final : public QObject {
  int code;
  std::function<void()> activate;
public:
  EditorKey(QWidget* target, int keyCode, std::function<void()> action)
      : QObject(target), code(keyCode), activate(std::move(action)) {
    target->installEventFilter(this);
  }
  bool eventFilter(QObject*, QEvent* event) override {
    if (event->type() != QEvent::ShortcutOverride && event->type() != QEvent::KeyPress) return false;
    auto* pressed = static_cast<QKeyEvent*>(event);
    const bool enter = code == Qt::Key_Return && pressed->key() == Qt::Key_Enter;
    if ((!enter && pressed->key() != code) || (pressed->modifiers() & ~Qt::KeypadModifier)) return false;
    event->accept();
    if (event->type() == QEvent::KeyPress && !pressed->isAutoRepeat()) activate();
    return true;
  }
};
void key(QWidget* w, int code, std::function<void()> fn) {
  new EditorKey(w, code, std::move(fn));
}
QString marked(QString name, bool dirty) {
  return dirty ? Inspector::tr("%1 · Not written").arg(name) : name;
}
QHBoxLayout* line(QVBoxLayout* box) {
  auto* row = new QHBoxLayout;
  row->setSpacing(3);
  box->addLayout(row);
  return row;
}

QLineEdit* input(QString name, QString id, QString value = {}) {
  auto* edit = new QLineEdit(value);
  edit->setObjectName(id);
  edit->setProperty("inputBase", value);
  edit->setAccessibleName(name);
  edit->setPlaceholderText(name);
  edit->setMinimumWidth(0);
  key(edit, Qt::Key_Escape, [edit, value] { edit->setText(value); edit->setModified(false); });
  key(edit, Qt::Key_F2, [edit] { edit->selectAll(); });
  return edit;
}

// Save the displayed value separately from the model value. For example a
// missing date displays today and an absent boolean displays "No value".
QVariant displayed(QWidget* w) {
  if (auto* edit = qobject_cast<QLineEdit*>(w)) return edit->text();
  if (auto* text = qobject_cast<QPlainTextEdit*>(w)) return text->toPlainText();
  if (auto* date = qobject_cast<QDateEdit*>(w)) return date->date();
  if (auto* choice = qobject_cast<QComboBox*>(w)) return choice->currentIndex();
  QStringList checked;
  if (auto* list = qobject_cast<QListWidget*>(w))
    for (int i = 0; i < list->count(); ++i)
      if (list->item(i)->checkState() == Qt::Checked) checked << list->item(i)->data(Qt::UserRole).toString();
  return checked;
}

void restoreValue(QWidget* w, const QVariant& value) {
  if (auto* edit = qobject_cast<QLineEdit*>(w)) edit->setText(value.toString());
  else if (auto* text = qobject_cast<QPlainTextEdit*>(w)) text->setPlainText(value.toString());
  else if (auto* date = qobject_cast<QDateEdit*>(w)) date->setDate(value.toDate());
  else if (auto* choice = qobject_cast<QComboBox*>(w)) choice->setCurrentIndex(value.toInt());
  else if (auto* list = qobject_cast<QListWidget*>(w)) {
    const auto checked = value.toStringList();
    for (int i = 0; i < list->count(); ++i) {
      auto* item = list->item(i);
      item->setCheckState(checked.contains(item->data(Qt::UserRole).toString()) ? Qt::Checked : Qt::Unchecked);
    }
  }
}

bool modified(QWidget* w) {
  return w && displayed(w) != w->property("inputBase");
}
void acceptValue(QWidget* w) {
  if (w) w->setProperty("inputBase", displayed(w));
}

struct SavedInput {
  QVariant value;
  int anchor = -1, position = -1;
  QString error;
};
} // namespace

void EditorInputs::focus() {
  auto* target = invalid ? invalid : primary;
  target->setFocus();
  for (auto* p = parentWidget(); p; p = p->parentWidget())
    if (auto* area = qobject_cast<QScrollArea*>(p)) { area->ensureWidgetVisible(target); break; }
}

namespace {
QString optionLabel(const J& v) {
  const auto name = display(v.at("label"));
  return v.value("deprecated", false) ? Inspector::tr("%1 (deprecated)").arg(name) : name;
}
ScalarInput scalar(QVBoxLayout* box, QString name, QString title, const J& def, const J& current,
              const J& value, const std::string& type, const QList<QPair<QString, QString>>& files = {}, bool single = false) {
  std::function<J()> read;
  QWidget* control = nullptr;
  QLineEdit* unit = nullptr;
  if (type == "boolean" || type == "enum") {
    auto* choice = new QComboBox;
    choice->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    choice->addItem(Inspector::tr("No value"));
    if (type == "boolean") {
      choice->addItem(Inspector::tr("True"), "true");
      choice->addItem(Inspector::tr("False"), "false");
    } else for (const auto& v : def.at("options")) {
      choice->addItem(optionLabel(v), display(v.at("id")));
      choice->setItemData(choice->count() - 1, plainTip(display(v.at("id"))), Qt::ToolTipRole);
    }
    const auto original = std::max(0, choice->findData(display(value)));
    choice->setCurrentIndex(original);
    key(choice, Qt::Key_Escape, [=] { choice->setCurrentIndex(original); });
    read = [=]() -> J {
      if (!choice->currentIndex()) return nullptr;
      if (type == "boolean") return choice->currentIndex() == 1;
      return choice->currentData().toString().toStdString();
    };
    control = choice;
  } else if (type == "multi_enum") {
    auto* list = new QListWidget;
    for (const auto& v : def.at("options")) {
      auto* item = new QListWidgetItem(optionLabel(v), list);
      item->setData(Qt::UserRole, display(v.at("id")));
      item->setToolTip(plainTip(display(v.at("id"))));
      item->setCheckState(std::find(value.begin(), value.end(), v.at("id")) == value.end() ? Qt::Unchecked : Qt::Checked);
    }
    key(list, Qt::Key_Escape, [list, value] {
      for (int i = 0; i < list->count(); ++i) {
        auto* item = list->item(i);
        const auto option = item->data(Qt::UserRole).toString().toStdString();
        item->setCheckState(std::find(value.begin(), value.end(), option) == value.end() ? Qt::Unchecked : Qt::Checked);
      }
    });
    read = [=] {
      J array = J::array();
      for (int i = 0; i < list->count(); ++i)
        if (list->item(i)->checkState() == Qt::Checked) array.push_back(list->item(i)->data(Qt::UserRole).toString().toStdString());
      return array;
    };
    control = list;
  } else if (type == "file_ref" && single) {
    auto* choice = new QComboBox;
    choice->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    choice->addItem(Inspector::tr("Not set"));
    for (const auto& [id, text] : files) choice->addItem(text, id);
    choice->setCurrentIndex(std::max(0, choice->findData(display(value))));
    read = [=]() -> J {
      if (!choice->currentIndex()) return nullptr;
      return choice->currentData().toString().toStdString();
    };
    control = choice;
  } else if (type == "text" && single) {
    auto* text = new QPlainTextEdit;
    text->setTabChangesFocus(true);
    text->setMaximumHeight(text->fontMetrics().height() * 6);
    text->setPlainText(display(value));
    key(text, Qt::Key_F2, [text] { text->selectAll(); });
    read = [=] { return J(text->toPlainText().toStdString()); };
    control = text;
  } else if (type == "date") {
    auto* date = new QDateEdit;
    date->setCalendarPopup(true);
    date->setMinimumDate(QDate(1, 1, 1));
    date->setDisplayFormat("yyyy-MM-dd");
    date->setDate(value.is_null() ? QDate::currentDate() : QDate::fromString(display(value), Qt::ISODate));
    key(date, Qt::Key_Escape, [date, before = date->date()] { date->setDate(before); });
    key(date, Qt::Key_F2, [date] { date->selectAll(); });
    read = [=] { return J(date->date().toString(Qt::ISODate).toStdString()); };
    control = date;
  } else {
    auto* edit = input(title, name, display(value));
    if (type == "decimal" || type == "integer") edit->setInputMethodHints(Qt::ImhFormattedNumbersOnly);
    read = [=] { return J(edit->text().toStdString()); };
    control = edit;
  }
  control->setObjectName(name);
  control->setAccessibleName(title);
  if (qobject_cast<QComboBox*>(control) || qobject_cast<QDateEdit*>(control)) ignoreIdleWheel(control);
  box->addWidget(control);
  if (def.contains("dimension") || current.contains("unit")) {
    unit = input(Inspector::tr("Unit"), name + "Unit", current.contains("unit") ? display(current.at("unit")) : QString());
    box->addWidget(unit);
  }
  return {control, unit, read};
}

QString validateScalar(const J& def, const std::string& type, const J& v, QLineEdit* unit) {
  if (v.is_null()) return {};
  if (type == "integer" || type == "decimal") {
    static const QRegularExpression number(R"(^-?(0|[1-9][0-9]*)(\.[0-9]+)?$)");
    const auto raw = display(v);
    bool validInteger = false;
    (void)raw.toLongLong(&validInteger);
    if (!number.match(raw).hasMatch() || (type == "integer" && !validInteger))
      return type == "integer" ? Inspector::tr("Enter an integer.") : Inspector::tr("Enter a decimal number.");
    auto dimension = def.value("dimension", "");
    if (!dimension.empty() && dimension != "dimensionless" && unit && unit->text().isEmpty())
      return Inspector::tr("Enter a unit.");
  } else if (type == "url") {
    const QUrl url(display(v), QUrl::StrictMode);
    if (!url.isValid() || url.isRelative()) return Inspector::tr("Enter an absolute URL.");
  } else if (type == "datetime" && !QDateTime::fromString(display(v), Qt::ISODate).isValid()) {
    return Inspector::tr("Enter an ISO date and time.");
  }
  return {};
}

// The bulk form keeps its explicit Keep / Set / Clear decisions.
void typed(QVBoxLayout* box, const J& def, J current, QString title, Send send, bool mixed = false) {
  auto id = def.at("id").get<std::string>();
  auto type = def.at("type").get<std::string>();
  auto name = "field-" + q(id);
  const J value = current.is_object() ? current.value("value", J{}) : J{};
  if (current.is_null() && !mixed) title += " · " + Inspector::tr("No value");
  box->addWidget(label(title));
  auto make = [=](std::string action) {
    return Request{"field", std::move(action), {}, {{"field", id}}, {}, {}};
  };
  auto [control, unit, read] = scalar(box, name, title, def, current, value, type);
  auto* row = line(box);
  auto apply = [=]() -> QString {
    auto v = read();
    auto r = make(v.is_null() ? "clear" : "set");
    if (auto problem = validateScalar(def, type, v, unit); !problem.isEmpty()) return problem;
    if (!v.is_null()) r.args["value"] = v;
    if (!v.is_null() && unit && !unit->text().isEmpty()) r.args["unit"] = unit->text().toStdString();
    return send(r);
  };
  row->addWidget(button(Inspector::tr("Keep"), name + "Keep", [=] { send(make("keep")); }));
  auto* set = button(Inspector::tr("Set"), name + "Set", [] {});
  row->addWidget(set);
  auto* clear = button(Inspector::tr("Clear"), name + "Clear", [=] { send(make("clear")); });
  row->addWidget(clear);
  {
    acceptValue(control);
    auto* error = label({});
    box->addWidget(error);
    error->hide();
    auto submit = [=] {
      error->setText(apply());
      error->setVisible(!error->text().isEmpty());
    };
    QObject::connect(set, &QPushButton::clicked, set, submit);
    key(control, Qt::Key_Return, submit);
    if (unit) key(unit, Qt::Key_Return, submit);
  }
}

using Assign = std::function<void(const J&, bool)>;
std::function<void()> tagInput(QVBoxLayout* box, const Values& choices, Assign assign) {
  auto* edit = input(Inspector::tr("Add tags"), "tagInput");
  box->addWidget(edit);
  auto* list = new QListWidget;
  list->setObjectName("tagChoices");
  list->setWordWrap(true);
  list->setResizeMode(QListView::Adjust);
  list->setAccessibleName(Inspector::tr("Matching tags"));
  list->setMaximumHeight(edit->sizeHint().height() * 5);
  list->hide();
  box->addWidget(list);
  auto canonical = [&choices](QString name) {
    auto hits = choices.filter(false, name.toStdString(), 1);
    if (hits && !hits->empty() && hits->front().exact) return q(choices.tags[hits->front().index].display);
    return name;
  };
  auto submit = [=](QString raw) {
    QSet<QString> seen;
    for (auto part : raw.split(QRegularExpression("[,\\r\\n]+"), Qt::SkipEmptyParts)) {
      const auto name = canonical(part.trimmed());
      if (!name.isEmpty() && !seen.contains(name)) assign(name.toStdString(), true);
      seen.insert(name);
    }
    edit->clear();
    list->hide();
  };
  QObject::connect(edit, &QLineEdit::textEdited, edit, [=](QString raw) {
    if (raw.contains(',') || raw.contains('\n') || raw.contains('\r')) {
      submit(raw);
      return;
    }
  });
  QObject::connect(edit, &QLineEdit::textChanged, list, [=, &choices](QString raw) {
    if (raw.isEmpty() || raw != edit->text()) return;
    list->clear();
    auto hits = choices.filter(false, raw.toStdString(), 20);
    if (hits && !raw.isEmpty()) {
      for (auto hit : *hits) {
        const auto& t = choices.tags[hit.index];
        auto title = Inspector::tr("%1 · %2 assets").arg(q(t.display)).arg(t.count);
        if (!t.dictionary) title += "\n" + Inspector::tr("not in dictionary");
        auto* item = new QListWidgetItem(title, list);
        item->setData(Qt::UserRole, q(t.display));
        item->setToolTip(title.toHtmlEscaped());
        if (hit.exact && q(t.display) != raw)
          (new QListWidgetItem(Inspector::tr("Keep \"%1\" as typed").arg(raw), list))->setData(Qt::UserRole, raw);
      }
    }
    list->setVisible(list->count() > 0);
  });
  QObject::connect(edit, &QLineEdit::returnPressed, edit, [=] { submit(edit->text()); });
  auto choose = [=](QListWidgetItem* item) {
    const auto name = item->data(Qt::UserRole).toString().toStdString();
    // Hiding a focused list moves focus out of the field, and leaving the
    // field commits its text. The partial search must be gone by then.
    edit->setFocus();
    edit->clear();
    list->hide();
    assign(name, true);
  };
  QObject::connect(list, &QListWidget::itemClicked, list, choose);
  key(list, Qt::Key_Return, [=] { if (list->currentItem()) choose(list->currentItem()); });
  key(edit, Qt::Key_Down, [=] { if (list->isVisible()) { list->setCurrentRow(0); list->setFocus(); } });
  QObject::connect(edit, &QLineEdit::textChanged, list, [=](QString v) { if (v.isEmpty()) list->hide(); });
  return [=] { submit(edit->text()); };
}

void categoryTree(QVBoxLayout* box, const Values& choices, const J& current, Assign assign, bool compact = false) {
  auto* filter = input(Inspector::tr("Search category paths"), "categorySearch");
  auto* tree = new QTreeWidget;
  tree->setHeaderHidden(true);
  tree->setObjectName("categoryTree");
  tree->setAccessibleName(Inspector::tr("Category paths"));
  tree->setMinimumWidth(0);
  tree->setMaximumHeight(filter->sizeHint().height() * 7);
  auto* toggle = button(compact ? Inspector::tr("Choose…") : Inspector::tr("Choose Categories…"), "chooseCategory", [=] {
    tree->setVisible(tree->isHidden());
    if (tree->isVisible()) tree->setFocus();
  });
  if (compact) {
    auto* row = line(box);
    row->addWidget(filter, 1);
    row->addWidget(toggle);
  } else {
    box->addWidget(toggle);
    box->addWidget(filter);
  }
  box->addWidget(tree);
  tree->hide();
  std::map<J, QTreeWidgetItem*> nodes;
  auto add = [&](const J& path) {
    auto* parent = tree->invisibleRootItem();
    J prefix = J::array();
    for (const auto& v : path) {
      prefix.push_back(v);
      auto*& node = nodes[prefix];
      if (!node) {
        node = new QTreeWidgetItem(parent, QStringList{display(v)});
        node->setData(0, Qt::UserRole, q(prefix.dump()));
        node->setToolTip(0, pathText(prefix).toHtmlEscaped());
        node->setCheckState(0, Qt::Unchecked);
      }
      parent = node;
    }
    return parent;
  };
  for (const auto& c : choices.categories) {
    auto* node = add(c.path);
    node->setText(0, node->text(0) + Inspector::tr(" · %1").arg(c.count) +
                       (c.dictionary ? QString() : " · " + Inspector::tr("not in dictionary")));
  }
  for (const auto& c : current) add(c)->setCheckState(0, Qt::Checked);
  QObject::connect(filter, &QLineEdit::textChanged, tree, [=](QString text) {
    tree->show();
    for (const auto& [path, node] : nodes) {
      bool match = pathText(path).replace(" / ", "/").contains(text, Qt::CaseInsensitive) ||
                   pathText(path).contains(text, Qt::CaseInsensitive);
      node->setHidden(!match);
      if (match && !text.isEmpty())
        for (auto* p = node->parent(); p; p = p->parent()) { p->setHidden(false); p->setExpanded(true); }
    }
  });
  QObject::connect(tree, &QTreeWidget::itemChanged, tree, [=](QTreeWidgetItem* node) {
    assign(J::parse(node->data(0, Qt::UserRole).toString().toStdString()), node->checkState(0) == Qt::Checked);
  });
}

// Predict and lay out exactly the same rows. The scroll area can then
// negotiate height for its actual viewport width, even for one long tag.
class ChipLayout final : public QLayout {
  QList<QLayoutItem*> items;
  int arrange(QRect area, bool place) const {
    int x = 0, y = 0, height = 0;
    for (auto* item : items) {
      const auto hint = item->sizeHint();
      const int width = std::min(hint.width(), area.width());
      if (x && x + width > area.width()) {
        y += height + spacing();
        height = x = 0;
      }
      if (place) item->setGeometry(QRect(area.x() + x, area.y() + y, width, hint.height()));
      height = std::max(height, hint.height());
      x += width + spacing();
    }
    return y + height;
  }
 public:
  ChipLayout(QVBoxLayout* box, bool category) {
    auto* host = new QWidget;
    host->setObjectName(category ? "categoryChips" : "tagChips");
    host->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Minimum);
    host->setLayout(this);
    setContentsMargins(0, 0, 0, 0);
    setSpacing(3);
    box->addWidget(host);
  }
  ~ChipLayout() override { qDeleteAll(items); }
  void addItem(QLayoutItem* item) override { items.append(item); }
  int count() const override { return static_cast<int>(items.size()); }
  QLayoutItem* itemAt(int i) const override { return items.value(i); }
  QLayoutItem* takeAt(int i) override { return i >= 0 && i < count() ? items.takeAt(i) : nullptr; }
  bool hasHeightForWidth() const override { return true; }
  int heightForWidth(int width) const override { return arrange(QRect(0, 0, width, 0), false); }
  // Qt derives the preferred height from this width. With zero it would
  // reserve a separate row for every chip.
  QSize sizeHint() const override {
    int width = 0;
    for (auto* item : items) width += item->sizeHint().width() + spacing();
    return {width, heightForWidth(QWIDGETSIZE_MAX)};
  }
  QSize minimumSize() const override { return {0, heightForWidth(QWIDGETSIZE_MAX)}; }
  void setGeometry(const QRect& area) override {
    QLayout::setGeometry(area);
    arrange(area, true);
  }
};

QHBoxLayout* chipRow(ChipLayout* chips) {
  auto* group = new QWidget;
  group->setMinimumWidth(1);
  auto* row = new QHBoxLayout(group);
  row->setContentsMargins(0, 0, 0, 0);
  row->setSpacing(0);
  chips->addWidget(group);
  return row;
}

// Elide only at paint time. Size hints, accessible names and the full text
// used for the next layout pass must not depend on the previous dock width.
class ChipLabel final : public QLabel {
  void paintEvent(QPaintEvent*) override {
    QStylePainter painter(this);
    auto area = contentsRect().adjusted(margin(), 0, -margin(), 0);
    auto shown = fontMetrics().elidedText(text(), Qt::ElideMiddle, area.width());
    painter.drawItemText(area, Qt::AlignVCenter | Qt::AlignLeft, palette(), isEnabled(), shown, foregroundRole());
    if (hasFocus() && rules::showFocus())
      rules::drawFocus(&painter, rect().adjusted(0, 0, -1, -1), palette().accent().color());
  }
};

class AddMissing final : public QPushButton {
 public:
  using QPushButton::QPushButton;
 private:
  void paintEvent(QPaintEvent*) override {
    QStylePainter painter(this);
    QStyleOptionButton option;
    initStyleOption(&option);
    const auto area = style()->subElementRect(QStyle::SE_PushButtonContents, &option, this);
    option.text = fontMetrics().elidedText(text(), Qt::ElideMiddle, area.width());
    painter.drawControl(QStyle::CE_PushButton, option);
  }
};

QLabel* chipLabel(QString title, bool removed, std::function<void()> act) {
  auto* l = new ChipLabel;
  l->setTextFormat(Qt::PlainText);
  l->setText(title);
  l->setMinimumWidth(1);
  l->setToolTip(title.toHtmlEscaped());
  auto font = l->font();
  font.setStrikeOut(removed);
  l->setFont(font);
  l->setBackgroundRole(QPalette::AlternateBase);
  l->setAutoFillBackground(true);
  l->setMargin(3);
  l->setFocusPolicy(Qt::StrongFocus);
  l->setAccessibleName(removed ? Inspector::tr("%1 · Removed").arg(title) : title);
  key(l, Qt::Key_Delete, act);
  return l;
}

void chipAction(QHBoxLayout* row, QString title, QString id, QString accessible, std::function<void()> act) {
  auto* b = button(title, id, act);
  b->setFixedWidth(std::max(b->sizeHint().height(), b->fontMetrics().horizontalAdvance(title) +
                            2 * b->style()->pixelMetric(QStyle::PM_ButtonMargin)));
  if (title == QStringLiteral("×")) {
    b->setFlat(true);
    row->parentWidget()->setBackgroundRole(QPalette::AlternateBase);
    row->parentWidget()->setAutoFillBackground(true);
  }
  b->setAccessibleName(accessible);
  b->setToolTip(accessible.toHtmlEscaped());
  key(b, Qt::Key_Delete, act);
  row->addWidget(b);
}

QWidget* chip(ChipLayout* chips, QString title, bool removed, bool added, std::function<void()> act) {
  auto* row = chipRow(chips);
  row->addWidget(chipLabel(added ? Inspector::tr("%1 · Added").arg(title) : title, removed, act), 1);
  chipAction(row, removed || added ? Inspector::tr("Undo") : Inspector::tr("×"), "chipAction",
             removed || added ? Inspector::tr("Undo %1").arg(title) : Inspector::tr("Remove %1").arg(title), act);
  return row->itemAt(0)->widget();
}
J customValue(const J& m, const J& id) {
  if (m.contains("custom_values"))
    for (const auto& item : m.at("custom_values")) if (item.at("field_id") == id) return item;
  return nullptr;
}
J definitions(J local, const J& library) {
  for (const auto& d : library)
    if (std::none_of(local.begin(), local.end(), [&](const J& v) { return v.at("id") == d.at("id"); }))
      local.push_back(d);
  J result = J::array();
  for (const auto& d : local) {
    const auto& scopes = d.at("scopes");
    if (!d.value("type", "").starts_with("plugin:") && std::find(scopes.begin(), scopes.end(), "asset") != scopes.end())
      result.push_back(d);
  }
  return result;
}
} // namespace

bool validRelation(const QString& text) {
  // manifest-1.0.schema.json, relKey. The vocabulary is open.
  static const QRegularExpression rel(R"(^(?:[a-z][a-z0-9_-]{0,63}|plugin:(?=[^:]{3,96}:)[a-z0-9](?:[a-z0-9-]{0,61}[a-z0-9])?(?:\.[a-z0-9](?:[a-z0-9-]{0,61}[a-z0-9])?)+:(?=[^:]{1,64}$)[a-z][a-z0-9_]*(?:[.-][a-z0-9_]+)*)\z)");
  return rel.match(text).hasMatch();
}
ScalarInput bulkScalar(QVBoxLayout* box, QString title, const nlohmann::json& def) {
  return scalar(box, "bulkValue", title, def, {}, {}, def.value("type", ""), {}, true);
}
QString validateInput(const nlohmann::json& def, const std::string& type, const nlohmann::json& value, QLineEdit* unit) {
  return validateScalar(def, type, value, unit);
}

std::function<void()> rules::tagField(QVBoxLayout* box, const Values& choices,
                                      std::vector<std::string>& values, std::function<void()> changed) {
  auto* chips = new ChipLayout(box, false);
  auto* host = chips->parentWidget();
  auto add = [=, &values](const J& value, bool initial) {
    const auto name = value.get<std::string>();
    if (!initial) {
      auto id = am::unicode::tag_search_key(name);
      if (!id || id->empty()) return;
      for (const auto& other : values) {
        auto existing = am::unicode::tag_search_key(other);
        if (existing && *existing == *id) return;
      }
      values.push_back(name);
      changed();
    }
    auto* label = chip(chips, q(name), false, false, [=, &values] {
      std::erase(values, name);
      for (auto* item : host->findChildren<QWidget*>(QString(), Qt::FindDirectChildrenOnly))
        if (item->property("sensitiveTag").toString() == q(name)) {
          item->hide();
          item->deleteLater();
        }
      chips->invalidate();
      host->updateGeometry();
      changed();
    });
    label->parentWidget()->setProperty("sensitiveTag", q(name));
    label->parentWidget()->findChild<QPushButton*>("chipAction")->setAutoDefault(false);
    if (!initial) {
      auto* input = host->findChild<QLineEdit*>("tagInput");
      chips->removeWidget(input);
      chips->addWidget(input);
    }
    chips->invalidate();
    host->updateGeometry();
  };
  for (const auto& name : values) add(name, true);
  auto finish = tagInput(box, choices, [add](const J& value, bool) { add(value, false); });
  auto* edit = box->parentWidget()->findChild<QLineEdit*>("tagInput");
  box->removeWidget(edit);
  chips->addWidget(edit);
  edit->setPlaceholderText(Inspector::tr("Add tag"));
  key(edit, Qt::Key_Return, finish);
  return finish;
}

void NewAsset::classification(QVBoxLayout* box, bool category) {
  auto* values = category ? &categories : &tags;
  auto* chips = new ChipLayout(box, category);
  auto* target = chips->parentWidget();
  target->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
  target->hide();
  auto& choices = actions->window->drafts->choices;
  Assign assign = [=, this](const J& value, bool add) {
    const auto pos = std::find(values->begin(), values->end(), value);
    if (add && pos == values->end()) {
      values->push_back(value);
      auto* label = chip(chips, category ? pathText(value) : display(value), false, false,
                         [=, this, item = J(value)] {
        if (category) {
          auto* tree = form->findChild<QTreeWidget*>("categoryTree");
          for (QTreeWidgetItemIterator it(tree); *it; ++it)
            if ((*it)->data(0, Qt::UserRole).toString() == q(item.dump()))
              (*it)->setCheckState(0, Qt::Unchecked);
        } else {
          values->erase(std::remove(values->begin(), values->end(), item), values->end());
          for (auto* child : target->findChildren<QWidget*>())
            if (child->property("tagValue").toString() == q(item.dump())) {
              child->hide();
              child->deleteLater();
            }
        }
      });
      label->parentWidget()->setProperty("tagValue", q(value.dump()));
    } else if (!add && pos != values->end()) {
      values->erase(pos);
      for (auto* child : target->findChildren<QWidget*>())
        if (child->property("tagValue").toString() == q(value.dump())) {
          child->hide();
          child->deleteLater();
        }
    }
    chips->invalidate();
    target->setVisible(!values->empty());
    target->updateGeometry();
  };
  if (category) {
    categoryTree(box, choices, *values, assign, true);
    form->findChild<QLineEdit*>("categorySearch")->setPlaceholderText(tr("Find category"));
  } else {
    finishTags = tagInput(box, choices, assign);
    auto* tagsEdit = form->findChild<QLineEdit*>("tagInput");
    tagsEdit->setPlaceholderText(tr("Add tag"));
    key(tagsEdit, Qt::Key_Return, finishTags);
  }
}

void showAddress(QVBoxLayout* box, QString label, QString url) {
  // The actions wrap when the panel is narrow.
  auto* line = new ChipLayout(box, false);
  line->parentWidget()->setObjectName("addressActions");
  const QUrl target(url, QUrl::StrictMode);
  auto* open = new QPushButton(label.replace('&', "&&"));
  open->setFlat(true);
  open->setObjectName("openLink");
  open->setToolTip(plainTip(url));
  open->setAccessibleDescription(url);
  open->setEnabled(target.isValid() && !target.host().isEmpty() &&
                   (target.scheme() == "https" || target.scheme() == "http"));
  auto font = open->font();
  font.setUnderline(open->isEnabled());
  open->setFont(font);
  QObject::connect(open, &QPushButton::clicked, open, [target] { QDesktopServices::openUrl(target); });
  line->addWidget(open);
  auto* copy = new QPushButton(Inspector::tr("Copy Link"));
  copy->setObjectName("copyLink");
  copy->setToolTip(plainTip(url));
  copy->setAccessibleDescription(url);
  QObject::connect(copy, &QPushButton::clicked, copy, [url] { QApplication::clipboard()->setText(url); });
  line->addWidget(copy);
}

bool Inspector::Detail::supported() const {
  static const QSet<QString> types{"string", "text", "integer", "decimal", "date", "datetime", "url",
                                   "file_ref", "boolean", "enum", "multi_enum", "tags", "categories",
                                   "authors", "links", "sources"};
  return types.contains(type);
}

QList<Inspector::Detail> Inspector::details(const Json& doc) const {
  QList<Detail> result;
  const auto m = doc.at("asset").value("metadata", J::object());
  const auto base = data.at("asset").value("metadata", J::object());
  auto add = [&](QString key, QString name, QString type, QString section = {}) {
    auto read = [&](const J& metadata) {
      auto v = metadata.value(key.section('.', 0, 0).toStdString(), J{});
      if (key.contains('.')) return v.is_object() ? v.value(key.section('.', 1).toStdString(), J{}) : J{};
      if (type == "categories") for (auto& c : v) c = J(c.at("path"));
      return v;
    };
    result.append({key, name, type, section, read(m), read(base), {}});
  };
  add("title", tr("Title"), "string");
  add("tags", tr("Tags"), "tags");
  add("categories", tr("Categories"), "categories");
  add("description", tr("Description"), "text", "description");
  add("dates.published", tr("Published"), "date", "properties");
  add("dates.acquired", tr("Acquired"), "date", "properties");
  add("authors", tr("Authors"), "authors", "authors");
  add("license.name", tr("License"), "string", "authors");
  add("license.spdx", tr("SPDX"), "string", "authors");
  add("license.url", tr("License URL"), "url", "authors");
  add("license.notice", tr("Notice"), "text", "authors");
  add("license.file_ref", tr("License file"), "file_ref", "authors");
  add("links", tr("Links"), "links", "links");
  auto sources = [](const J& document) {
    return document.value("origin", J::object()).value("sources", J::array());
  };
  result.append({"sources", tr("Sources"), "sources", "sources", sources(doc), sources(data), {}});
  auto defs = doc.value("field_definitions", J::array());
  for (const auto& def : window->drafts->definitions)
    if (std::none_of(defs.begin(), defs.end(), [&](const J& v) { return v.at("id") == def.at("id"); }))
      defs.push_back(def);
  for (const auto& def : defs) {
    if (def.at("id") == am::model_axis::field_id) continue;
    const auto& scopes = def.at("scopes");
    if (std::find(scopes.begin(), scopes.end(), "asset") == scopes.end()) continue;
    const auto& id = def.at("id");
    result.append({"field-" + display(id), display(def.at("name")), display(def.at("type")), "fields",
                   customValue(m, id), customValue(base, id), def});
  }
  return result;
}

QString Inspector::formatted(const Detail& entry) const {
  if (entry.missing()) return tr("Not set");
  const auto& v = entry.definition.is_null() ? entry.value : entry.value.at("value");
  if (!entry.supported() && v.is_structured()) return tr("Unsupported field type");
  if (entry.type == "file_ref") return originalName(display(v));
  if (entry.type == "boolean") return v == true ? tr("True") : tr("False");
  if (entry.type == "enum" || entry.type == "multi_enum") {
    QStringList names;
    for (const auto& option : entry.definition.at("options"))
      if (v == option.at("id") || (v.is_array() && std::find(v.begin(), v.end(), option.at("id")) != v.end()))
        names << display(option.at("label"));
    if (names.isEmpty()) return v.is_array() ? tr("None") : display(v);
    return names.join(", ");
  }
  if (v.is_array()) {
    QStringList items;
    for (const auto& item : v) {
      if (entry.type == "authors") {
        auto name = display(item.at("name"));
        if (item.contains("role")) name += " · " + display(item.at("role"));
        items << name;
      } else if (entry.type == "links") items << display(item.at("rel")) + " · " + display(item.at("url"));
      else items << (entry.type == "categories" ? pathText(item) : display(item));
    }
    return items.join("\n");
  }
  if (v == "") return tr("Empty string");
  return display(v) + (entry.value.contains("unit") ? " " + display(entry.value.at("unit")) : QString());
}

void Inspector::readRow(QVBoxLayout* box, const Detail& entry) {
  auto* host = new QWidget;
  host->setObjectName("row-" + entry.key);
  host->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Minimum);
  auto* layout = new QVBoxLayout(host);
  layout->setContentsMargins(2, 1, 2, 1);
  layout->setSpacing(2);
  const auto name = marked(entry.title, entry.changed());
  const auto value = formatted(entry);
  host->setAccessibleName(name);
  host->setAccessibleDescription(value);
  if (entry.type == "authors" && entry.value.is_array()) {
    QStringList keys;
    for (const auto& item : entry.value)
      if (item.contains("id")) keys << display(item.at("name")) + " · " + display(item.at("id"));
    host->setToolTip(keys.join('\n'));
  }
  auto* title = label(name);
  auto font = title->font();
  font.setBold(true);
  title->setFont(font);
  auto* header = line(layout);
  header->addWidget(title, 1);
  // These sections hold one field, so its name would repeat the heading.
  const bool headed = (entry.section == "description" || entry.section == "links") && !entry.changed();
  title->setHidden(headed || entry.key == "title");
  host->setFocusPolicy(Qt::StrongFocus);
  if (canEdit() && entry.supported()) {
    auto* pencil = new QToolButton;
    pencil->setObjectName("edit-" + entry.key);
    pencil->setAutoRaise(true);
    pencil->setText(QStringLiteral("✎"));
    pencil->setAccessibleName(tr("Edit %1").arg(entry.title));
    pencil->setToolTip(pencil->accessibleName() + " (F2)");
    pencil->setFocusPolicy(Qt::NoFocus);
    auto policy = pencil->sizePolicy();
    policy.setRetainSizeWhenHidden(true);
    pencil->setSizePolicy(policy);
    pencil->hide();
    header->addWidget(pencil, 0, Qt::AlignTop);
    auto edit = [this, entry] { startRow(entry); };
    connect(pencil, &QToolButton::clicked, host, edit);
    key(host, Qt::Key_F2, edit);
    if (entry.changed())
      header->addWidget(button(tr("Undo"), "undo-" + entry.key, [this, entry] {
        if (flushInputs()) {
          const auto problem = applyValue(entry, entry.original);
          if (!problem.isEmpty()) window->warn(problem);
        }
      }));
  } else host->setAccessibleDescription(tr("%1 · Read only").arg(value));
  auto selectable = [](QLabel* l) {
    l->setTextInteractionFlags(Qt::TextSelectableByMouse);
    l->setFocusPolicy(Qt::NoFocus);
  };
  // The row copies the whole value. Each chip keeps its own T-103 menu.
  auto copy = [value = entry.value == "" ? QString() : value](QWidget* target) {
    target->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(target, &QWidget::customContextMenuRequested, target, [target, value](QPoint p) {
      auto* menu = new QMenu(target);
      menu->setAttribute(Qt::WA_DeleteOnClose);
      menu->addAction(icons::get(icons::Name::Copy), tr("Copy Value"), [value] { QApplication::clipboard()->setText(value); });
      menu->popup(target->mapToGlobal(p));
    });
  };
  copy(host);
  if ((entry.type == "tags" || entry.type == "categories") && !entry.missing()) {
    const bool category = entry.type == "categories";
    auto* chips = new ChipLayout(layout, category);
    for (const auto& item : entry.value) {
      auto* l = label(category ? pathText(item) : display(item));
      selectable(l);
      l->setMargin(3);
      l->setBackgroundRole(QPalette::AlternateBase);
      l->setAutoFillBackground(true);
      l->setMinimumWidth(1);
      l->setWordWrap(false);
      l->setToolTip(l->text().toHtmlEscaped());
      chipRow(chips)->addWidget(l);
      bindManager(l, category, item);
    }
  } else if (entry.type == "links" && !entry.missing()) {
    auto* rows = new QWidget;
    auto* list = new QVBoxLayout(rows);
    list->setContentsMargins(0, 0, 0, 0);
    for (const auto& item : entry.value) {
      const auto url = display(item.at("url"));
      list->addWidget(label(display(item.at("rel")) + " · " + addressText(url)));
      showAddress(list, tr("Open Link"), url);
    }
    if (headed) header->insertWidget(0, rows, 1);
    else layout->addWidget(rows);
  } else {
    auto* l = label(value);
    if (entry.key == "title") {
      auto f = l->font();
      f.setBold(true);
      f.setPointSizeF(f.pointSizeF() * 1.15);
      l->setFont(f);
      header->insertWidget(0, l, 1);
      if (entry.changed()) header->insertWidget(1, label(tr("Not written")));
    }
    l->setObjectName("value-" + entry.key);
    auto policy = l->sizePolicy();  // Keeps the height-for-width flag of a wrapped label.
    policy.setHorizontalPolicy(QSizePolicy::Ignored);
    l->setSizePolicy(policy);
    selectable(l);
    copy(l);
    if (headed) header->insertWidget(0, l, 1);
    else if (entry.key != "title") layout->addWidget(l);
  }
  for (auto* l : host->findChildren<QLabel*>()) {
    l->setProperty("detailRow", QVariant::fromValue(host));
    l->installEventFilter(this);
  }
  host->setProperty("detailRow", QVariant::fromValue(host));
  host->installEventFilter(this);
  box->addWidget(host);
}

bool Inspector::rowEvent(QObject* object, QEvent* event) {
  switch (event->type()) {
    case QEvent::Enter: case QEvent::Leave: case QEvent::FocusIn: case QEvent::FocusOut:
    case QEvent::MouseButtonDblClick: case QEvent::KeyPress: break;
    default: return false;
  }
  auto* host = object->property("detailRow").value<QWidget*>();
  if (!host) return false;
  auto* pencil = host->findChild<QToolButton*>();
  if (object == host && pencil) {
    switch (event->type()) {
      case QEvent::Enter: case QEvent::FocusIn: pencil->show(); break;
      case QEvent::Leave: pencil->setVisible(host->hasFocus()); break;
      case QEvent::FocusOut: pencil->setVisible(host->underMouse()); break;
      default: break;
    }
  }
  if (event->type() == QEvent::MouseButtonDblClick && pencil &&
      static_cast<QMouseEvent*>(event)->button() == Qt::LeftButton) {
    pencil->click();
    return true;
  }
  if (event->type() == QEvent::KeyPress) {
    auto k = static_cast<QKeyEvent*>(event)->key();
    if (k != Qt::Key_Up && k != Qt::Key_Down) return false;
    const auto rows = scroll->findChildren<QWidget*>(QRegularExpression("^row-"));
    int step = k == Qt::Key_Up ? -1 : 1;
    for (auto n = rows.indexOf(host) + step; n >= 0 && n < rows.size(); n += step)
      if (rows[n]->isVisible()) { rows[n]->setFocus(); break; }
    return true;
  }
  return false;
}

void Inspector::startRow(const Detail& entry) {
  if (!canEdit() || !entry.supported() || focusEditor(entry.key) || !flushInputs()) return;
  editing = entry.key;
  collapsed.remove(entry.section);
  refreshDraft();
  if (dockInput) dockInput->focus();
}

void Inspector::finishRow(bool confirm, bool returnFocus) {
  auto* control = dockInput;
  if (!control) return;
  if (confirm && !control->commit(returnFocus)) { control->focus(); return; }
  dockInput = nullptr;
  editing.clear();
  inputChanged();
  const auto id = control->asset, name = control->field;
  // Retire after the key, focus or button handler has returned.
  QTimer::singleShot(0, this, [this, id, name, returnFocus] {
    if (dockInput || editedAsset() != id) return;
    refreshDraft();
    if (!returnFocus) return;
    auto* target = scroll->findChild<QWidget*>("row-" + name);
    if (!target) target = scroll->findChild<QWidget*>("fill-" + name);
    if (target) target->setFocus();
  });
}

QString Inspector::applyValue(const Detail& entry, Json next) {
  const auto& k = entry.key;
  const auto doc = window->drafts->overlay(data);
  const auto m = doc.at("asset").value("metadata", J::object());
  auto send = [this](Request r) { return window->drafts->add(data, std::move(r)); };
  if (k == "tags" || k == "categories") {
    const bool category = k == "categories";
    auto current = m.value(k.toStdString(), J::array());
    if (category) for (auto& item : current) item = J(item.at("path"));
    // Preserve element actions for rebasing and cancellation in DraftQueue.
    for (bool add : {false, true}) {
      const auto& other = add ? current : next;
      for (const auto& item : (add ? next : current)) {
        if (std::find(other.begin(), other.end(), item) != other.end()) continue;
        auto problem = send({category ? "category" : "tag", add ? "add" : "remove", {}, {{"value", item}}, {}, {}});
        if (!problem.isEmpty()) return problem;
      }
    }
    return {};
  }
  const auto custom = !entry.definition.is_null();
  const auto field = custom ? entry.definition.at("id").get<std::string>() : k.section('.', 0, 0).toStdString();
  // Compose siblings from the latest projection, even before a queued redraw.
  if (!custom && k.contains('.')) {
    const auto member = k.section('.', 1).toStdString();
    auto object = m.value(field, J::object());
    if (next.is_null()) object.erase(member);
    else object[member] = next;
    next = object.empty() ? J(nullptr) : object;
  }
  Request r{custom ? "field" : "meta", next.is_null() ? "clear" : "set", {}, {{"field", field}}, {}, {}};
  if (!next.is_null()) {
    r.args["value"] = custom ? next.at("value") : next;
    if (custom && next.contains("unit")) r.args["unit"] = next.at("unit");
  }
  return send(std::move(r));
}

EditorInputs* Inspector::fieldEditor(QVBoxLayout* box, const Detail& entry, bool inlineEdit, QLabel* caption) {
  auto* host = new EditorInputs;
  host->asset = editedAsset();
  host->field = entry.key;
  const auto k = entry.key;
  const auto name = k == "title" ? QString("inlineTitle") : k == "description" ? QString("inlineDescription") :
                    k == "license.name" ? QString("inlineLicense") : k.startsWith("field-") ? k : "inline-" + k;
  host->setObjectName("input-" + k);
  host->setAccessibleName(tr("Editing %1").arg(entry.title));
  host->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Minimum);
  box->addWidget(host);
  auto* columns = new QHBoxLayout(host);
  const int inset = inlineEdit ? 2 : 0;
  columns->setContentsMargins(inset, inset, inset, inset);
  auto* layout = new QVBoxLayout;
  columns->addLayout(layout, 1);
  auto* header = inlineEdit ? line(layout) : new QHBoxLayout;
  if (!inlineEdit) {
    columns->addLayout(header);
    columns->setAlignment(header, Qt::AlignTop);
  }
  auto* headingLabel = caption ? caption : label(entry.title);
  headingLabel->setText(marked(entry.title, entry.changed()));
  if (!caption) header->addWidget(headingLabel, 1);
  auto* error = label({});
  host->error = error;
  error->setObjectName(name + "Error");
  error->hide();
  auto changed = [this, host] {
    host->invalid = nullptr;
    host->error->hide();
    if (host->pending) inputChanged();
  };
  auto confirm = [this, host, inlineEdit] {
    if (inlineEdit) finishRow(true, true);
    else if (!host->commit(true)) host->focus();
  };
  host->cancel = [this] { finishRow(false, true); };
  auto keys = [=](QWidget* w) {
    key(w, Qt::Key_Return, confirm);
    key(w, Qt::Key_Escape, [host] { host->cancel(); });
  };
  if (k == "sources") {
    struct Row {
      SourceInput* input;
      J initial;
      std::string id;
    };
    auto rows = std::make_shared<std::vector<Row>>();
    auto* list = new QVBoxLayout;
    layout->addLayout(list);
    auto dirty = [](const Row& r) { return r.id.empty() || r.input->value() != r.initial; };
    host->pending = [rows, dirty] { return std::any_of(rows->begin(), rows->end(), dirty); };
    auto submit = [=, this](SourceInput* target, std::string operation, std::string id) {
      if (windowInputs.value(k) != host || !host->isEnabled() || host->asset != editedAsset()) return true;
      std::vector<Request> batch;
      auto fail = [=](QString reason, QWidget* control) {
        host->invalid = control;
        error->setText(reason);
        error->show();
        inputChanged();
        return false;
      };
      for (const auto& row : *rows) {
        if ((target == row.input && operation == "remove") || !dirty(row)) continue;
        if (auto problem = row.input->validate(); !problem.isEmpty()) return fail(problem, row.input->name);
        auto args = row.input->value();
        if (!row.id.empty()) args["source_id"] = row.id;
        batch.push_back({"source", row.id.empty() ? "add" : "set", {}, args, {}, {}});
      }
      if (!operation.empty())
        batch.push_back({"source", operation, {}, {{"source_id", id}}, {}, {}});
      if (batch.empty()) return true;
      auto problem = window->drafts->addTogether(data, std::move(batch));
      if (!problem.isEmpty()) return fail(problem, target ? static_cast<QWidget*>(target) : host->primary);
      error->hide();
      // Rebuild after the signal returns, including IDs allocated by fold.
      rows->clear();
      QTimer::singleShot(0, host, [this, host] {
        if (windowInputs.value("sources") == host) host->cancel();
      });
      inputChanged();
      return true;
    };
    host->commit = [submit](bool) { return submit(nullptr, {}, {}); };
    auto append = [=, this](const J& item, bool removed) {
      auto* wrapper = new QWidget;
      auto* stack = new QVBoxLayout(wrapper);
      stack->setContentsMargins(0, 0, 0, 0);
      list->addWidget(wrapper);
      auto* row = line(stack);
      auto* control = new SourceInput(window->drafts, window->config.data.last_source_kind, item);
      row->addWidget(control, 1);
      const auto id = item.value("id", "");
      control->setEnabled(!removed);
      if (!removed) rows->push_back({control, control->value(), id});
      for (auto* edit : {control->name, control->url}) {
        key(edit, Qt::Key_Escape, [host] { host->cancel(); });
        connect(edit, &QLineEdit::returnPressed, host, [edit, confirm] {
          // Return belongs to the completion popup while choosing a source.
          if (edit->completer() && edit->completer()->popup()->isVisible()) return;
          confirm();
        });
      }
      connect(control, &SourceInput::changed, host, changed);
      auto* actions = row;
      if (item.contains("claims") && am::repository::unconfirmed_source(am::metadata::Json(item)) && !removed) {
        actions = line(stack);
        actions->addWidget(label(tr("From folder name · not confirmed")), 1);
        actions->addWidget(button(tr("Confirm"), "confirmSource", [=] { submit(control, "confirm", id); }));
      }
      auto* remove = button(removed ? tr("Undo") : tr("Remove"), removed ? "undoSource" : "removeSource",
                           [=] {
        if (id.empty()) {
          std::erase_if(*rows, [control](const Row& r) { return r.input == control; });
          wrapper->hide();
          wrapper->setParent(nullptr);
          wrapper->deleteLater();
          host->primary = host->findChild<QPushButton*>("addSource");
          changed();
          return;
        }
        submit(control, removed ? "undo" : "remove", id);
      });
      remove->setAccessibleName(removed ? tr("Undo source removal") : tr("Remove source"));
      actions->addWidget(remove);
      return control;
    };
    for (const auto& original : entry.original) {
      const auto found = std::find_if(entry.value.begin(), entry.value.end(), [&](const J& item) {
        return item.at("id") == original.at("id");
      });
      const bool removed = found == entry.value.end();
      append(removed ? original : *found, removed);
    }
    for (const auto& item : entry.value)
      if (std::none_of(entry.original.begin(), entry.original.end(), [&](const J& v) { return v.at("id") == item.at("id"); }))
        append(item, false);
    auto* add = button(tr("Add Source"), "addSource", [=] {
      append(J::object(), false)->name->setFocus();
      changed();
    });
    layout->addWidget(add, 0, Qt::AlignLeft);
    host->primary = add;
    layout->addWidget(error);
    connect(qApp, &QApplication::focusChanged, host, [host](QWidget* old, QWidget* next) {
      if (next && old && host->isAncestorOf(old) && !host->isAncestorOf(next) &&
          !QApplication::activePopupWidget() && host->isVisible() && host->pending()) host->commit(false);
    });
    return host;
  }
  const bool classification = k == "tags" || k == "categories";
  auto written = std::make_shared<J>(entry.original);
  auto missing = std::make_shared<bool>(entry.missing());
  QPushButton* undo = nullptr;
  if (!inlineEdit) {
    undo = button(tr("Undo"), "undo-" + k, [this, entry, host, written] {
      const auto problem = applyValue(entry, *written);
      if (problem.isEmpty()) host->cancel();
      else window->warn(problem);
    });
    header->addWidget(undo);
    undo->setVisible(entry.changed());
  }
  std::function<QString(J&, bool)> collect;
  if (classification) {
    const bool category = k == "categories";
    auto values = std::make_shared<J>(entry.value.is_array() ? entry.value : J::array());
    auto initial = std::make_shared<J>(*values);
    auto* chips = new ChipLayout(layout, category);
    auto* target = chips->parentWidget();
    auto redraw = [=, this] {
      while (auto* item = chips->takeAt(0)) {
        item->widget()->hide();
        item->widget()->setParent(nullptr);
        item->widget()->deleteLater();
        delete item;
      }
      const auto original = written->is_array() ? *written : J::array();
      auto all = original;
      for (const auto& v : *values)
        if (std::find(all.begin(), all.end(), v) == all.end()) all.push_back(v);
      for (const auto& v : all) {
        const bool removed = std::find(values->begin(), values->end(), v) == values->end();
        const bool added = std::find(original.begin(), original.end(), v) == original.end();
        auto* l = chip(chips, category ? pathText(v) : display(v), removed, added, [=] {
          if (category) {
            auto* tree = host->findChild<QTreeWidget*>("categoryTree");
            for (QTreeWidgetItemIterator it(tree); *it; ++it)
              if ((*it)->data(0, Qt::UserRole).toString() == q(v.dump()))
                (*it)->setCheckState(0, removed ? Qt::Checked : Qt::Unchecked);
          } else {
            if (removed) values->push_back(v);
            else values->erase(std::remove(values->begin(), values->end(), v), values->end());
            changed();
            if (!inlineEdit) host->commit(false);
            host->primary->setFocus();
            host->redraw();
          }
        });
        bindManager(l, category, v);
      }
      chips->invalidate();
      target->updateGeometry();
    };
    host->redraw = redraw;
    Assign assign = [=](const J& value, bool add) {
      auto pos = std::find(values->begin(), values->end(), value);
      if (add && pos == values->end()) values->push_back(value);
      else if (!add && pos != values->end()) values->erase(pos);
      else return;
      changed();
      redraw();
      if (!inlineEdit && !host->submitting) host->commit(false);
    };
    std::function<void()> submit;
    if (category) {
      categoryTree(layout, window->drafts->choices, *values, assign, !inlineEdit);
      host->primary = host->findChild<QLineEdit*>("categorySearch");
      keys(host->primary);
      keys(host->findChild<QTreeWidget*>("categoryTree"));
    } else {
      submit = tagInput(layout, window->drafts->choices, assign);
      auto* edit = host->findChild<QLineEdit*>("tagInput");
      host->primary = edit;
      connect(edit, &QLineEdit::textChanged, host, changed);
      key(edit, Qt::Key_Return, [=] {
        if (edit->text().isEmpty()) confirm();
        else submit();
      });
      key(edit, Qt::Key_Escape, [host] { host->cancel(); });
    }
    redraw();
    host->pending = [=] {
      return *values != *initial || (!category && !static_cast<QLineEdit*>(host->primary)->text().isEmpty());
    };
    host->accept = [=] { *initial = *values; };
    if (!inlineEdit) {
      host->sync = [=](const J& value, const J& original, bool dirty) {
        if (*initial != (value.is_array() ? value : J::array())) return false;
        const bool redrawn = *written != original;
        *written = original;
        if (redrawn) redraw();
        headingLabel->setText(marked(entry.title, dirty));
        undo->setVisible(dirty);
        return true;
      };
    }
    collect = [=](J& out, bool) {
      if (submit && !host->submitting && (inlineEdit || *values == *initial)) {
        host->submitting = true;
        submit();
        host->submitting = false;
      }
      out = *values;
      return QString();
    };
  } else if (k == "authors" || k == "links") {
    const bool authors = k == "authors";
    auto* items = new QWidget;
    auto* list = new QVBoxLayout(items);
    list->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(items);
    auto append = [=](J item) {
      auto* pair = new QWidget;
      auto* fieldsBox = new QHBoxLayout(pair);
      fieldsBox->setContentsMargins(0, 0, 0, 0);
      const auto n = QString::number(list->count());
      auto* first = input(authors ? tr("Name") : tr("URL"), (authors ? "author-" : "link-") + n,
                          q(item.value(authors ? "name" : "url", "")));
      auto* second = input(authors ? tr("Role") : tr("Relation"), (authors ? "role-" : "rel-") + n,
                           q(item.value(authors ? "role" : "rel", authors ? "" : "source")));
      if (!authors) first->setPlaceholderText(tr("https://example.com/page"));
      if (item.contains("id")) first->setProperty("authorId", display(item.at("id")));
      first->setProperty("existing", !item.empty());
      second->setProperty("hasRole", item.contains("role"));
      for (auto* edit : {first, second}) {
        keys(edit);
        fieldsBox->addWidget(edit, edit == first ? 2 : 1);
        connect(edit, &QLineEdit::textChanged, host, changed);
      }
      if (!authors && !inlineEdit) {
        auto* move = button(tr("Move to Sources"), "moveSource", [=, this] {
          const auto address = first->text().trimmed();
          if (windowInputs.value(k) != host || second->text() != "source" || address.isEmpty()) return;
          const auto parsed = parseTelegram(address);
          const bool telegram = !parsed.url.isEmpty();
          J args{{"kind", telegram ? "telegram_channel" : "website"},
                 {"url", (telegram ? parsed.url : address).toStdString()}};
          if (telegram && !parsed.name.isEmpty()) args["name"] = parsed.name.toStdString();
          // Collect the remaining links using the same validation as a normal edit.
          pair->setProperty("removed", true);
          host->setProperty("movingSource", QByteArray::fromStdString(args.dump()));
          if (!host->commit(true)) pair->setProperty("removed", false);
          else pair->hide();
          host->setProperty("movingSource", {});
        });
        auto visible = [=] { move->setVisible(second->text() == "source" && !first->text().trimmed().isEmpty()); };
        for (auto* edit : {first, second}) connect(edit, &QLineEdit::textChanged, move, visible);
        fieldsBox->addWidget(move);
        visible();
      }
      auto* remove = button(tr("×"), "remove-" + k + n, [=] {
        pair->hide();
        pair->setProperty("removed", true);
        if (host->primary == first) host->primary = host->findChild<QPushButton*>("add-" + k);
        changed();
      });
      remove->setAccessibleName(authors ? tr("Remove author") : tr("Remove link"));
      remove->setFixedWidth(remove->sizeHint().height());
      fieldsBox->addWidget(remove);
      list->addWidget(pair);
      return first;
    };
    for (const auto& item : entry.value) {
      auto* edit = append(item);
      if (!host->primary) host->primary = edit;
    }
    auto* add = button(authors ? tr("Add Author") : tr("Add Link"), "add-" + k, [=] {
      append(J::object())->setFocus();
    });
    layout->addWidget(add, 0, inlineEdit ? Qt::Alignment{} : Qt::AlignLeft);
    if (!host->primary) host->primary = append(J::object());
    auto read = [=](QList<QList<QLineEdit*>>* inputs = nullptr) {
      J result = J::array();
      for (int n = 0; n < list->count(); ++n) {
        auto* pair = list->itemAt(n)->widget();
        if (pair->property("removed").toBool()) continue;
        const auto edits = pair->findChildren<QLineEdit*>();
        const auto first = authors ? edits[0]->text() : edits[0]->text().trimmed();
        const auto second = edits[1]->text();
        if (!edits[0]->property("existing").toBool() && first.isEmpty() &&
            (authors ? second.isEmpty() : second == "source")) continue;
        if (inputs) inputs->append(edits);
        J item;
        item[authors ? "name" : "url"] = first.toStdString();
        if (!authors || !second.isEmpty() || (edits[1]->property("hasRole").toBool() && !modified(edits[1])))
          item[authors ? "role" : "rel"] = second.toStdString();
        if (edits[0]->property("authorId").isValid()) item["id"] = edits[0]->property("authorId").toString().toStdString();
        result.push_back(item);
      }
      return result;
    };
    auto baseline = std::make_shared<J>(read());
    host->pending = [=] { return read() != *baseline; };
    host->accept = [=] { *baseline = read(); };
    host->sync = [=](const J& value, const J& original, bool dirty) {
      if (read() != (value.is_array() ? value : J::array())) return false;
      *written = original;
      if (undo) undo->setVisible(dirty);
      headingLabel->setText(marked(entry.title, dirty));
      return true;
    };
    collect = [=](J& out, bool) {
      QList<QList<QLineEdit*>> inputs;
      out = read(&inputs);
      if (!authors) for (qsizetype n = 0; n < inputs.size(); ++n) {
        const auto& item = out.at(static_cast<size_t>(n));
        if (!validRelation(display(item.at("rel")))) {
          host->invalid = inputs[n][1];
          return tr("Enter a valid relation key.");
        }
        if (auto problem = validateScalar({}, "url", item.at("url"), nullptr); !problem.isEmpty()) {
          host->invalid = inputs[n][0];
          if (QUrl(display(item.at("url"))).isRelative()) return tr("Start the address with https://");
          return problem;
        }
      }
      if (out.empty()) out = nullptr;
      return QString();
    };
  } else {
    const auto& def = entry.definition;
    auto value = entry.value;
    if (!def.is_null() && !value.is_null()) value = J(value.at("value"));
    QList<QPair<QString, QString>> names;
    if (entry.type == "file_ref")
      for (const auto& f : data.at("files")) {
        const auto id = display(f.at("id"));
        names.append({id, originalName(id)});
      }
    auto [control, unit, read] = scalar(layout, name, entry.title, def, entry.value, value, entry.type.toStdString(), names, true);
    host->primary = control;
    for (auto* w : {control, static_cast<QWidget*>(unit)}) {
      if (!w) continue;
      keys(w);
      acceptValue(w);
      if (auto* edit = qobject_cast<QLineEdit*>(w)) connect(edit, &QLineEdit::textChanged, host, changed);
      else if (auto* text = qobject_cast<QPlainTextEdit*>(w)) connect(text, &QPlainTextEdit::textChanged, host, changed);
      else if (auto* date = qobject_cast<QDateEdit*>(w)) connect(date, &QDateEdit::dateChanged, host, changed);
      else if (auto* choice = qobject_cast<QComboBox*>(w)) connect(choice, &QComboBox::currentIndexChanged, host, changed);
      else if (auto* list = qobject_cast<QListWidget*>(w)) connect(list, &QListWidget::itemChanged, host, changed);
    }
    host->accept = [=] { acceptValue(control); acceptValue(unit); };
    host->pending = [=] { return modified(control) || modified(unit); };
    host->sync = [=](const J& value, const J& original, bool dirty) {
      if (value.is_null() || read() != (def.is_null() ? value : J(value.at("value")))) return false;
      if (unit && unit->text() != (value.contains("unit") ? display(value.at("unit")) : QString())) return false;
      *written = original;
      *missing = false;
      if (undo) undo->setVisible(dirty);
      headingLabel->setText(marked(entry.title, dirty));
      return true;
    };
    collect = [=](J& out, bool) {
      auto v = read();
      if (inlineEdit && ((v == "" && value != "") || (v.is_array() && v.empty()))) v = nullptr;
      if (!inlineEdit && v == "" && (k.startsWith("license.") ||
          (entry.type != "string" && entry.type != "text"))) v = nullptr;
      if (entry.type == "datetime" && !v.is_null()) {
        static const QRegularExpression utc(R"(^[0-9]{4}-[0-9]{2}-[0-9]{2}T[0-9]{2}:[0-9]{2}:[0-9]{2}(\.[0-9]+)?Z\z)");
        if (!utc.match(display(v)).hasMatch()) return tr("Enter a UTC timestamp such as 2026-01-01T12:30:00Z.");
      }
      if (auto problem = validateScalar(def, entry.type.toStdString(), v, unit); !problem.isEmpty()) return problem;
      if (def.is_null() || v.is_null()) out = v;
      else {
        out = {{"field_id", def.at("id")}, {"value", v}};
        if (unit && !unit->text().isEmpty()) out["unit"] = unit->text().toStdString();
      }
      return QString();
    };
    if (inlineEdit && entry.type == "date" && !entry.missing())
      header->addWidget(button(tr("Clear"), name + "Clear", [=] { control->setProperty("cleared", true); confirm(); }));
  }
  layout->addWidget(error);
  host->commit = [=, this](bool explicitSet) {
    // A catalog reload temporarily has no row. The input still belongs to
    // the previous asset until selection restoration has finished.
    if (host->asset != editedAsset() || !window->drafts->editable() || data.value("in_trash", false)) return true;
    if (!inlineEdit && (windowInputs.value(k) != host || !host->isEnabled())) return true;
    const bool clear = host->primary->property("cleared").toBool();
    // In a row only a date looks filled before its first change: it shows today.
    const bool accepted = explicitSet && *missing && !classification && (!inlineEdit || entry.type == "date");
    const auto move = host->property("movingSource");
    if (!clear && !host->pending() && !accepted && !move.isValid()) return true;
    J next;
    auto problem = clear ? QString() : collect(next, explicitSet);
    if (problem.isEmpty() && move.isValid()) {
      Request links{"meta", next.is_null() ? "clear" : "set", {}, {{"field", "links"}}, {}, {}};
      if (!next.is_null()) links.args["value"] = next;
      problem = window->drafts->addTogether(data, {
          {"source", "add", {}, J::parse(move.toByteArray().toStdString()), {}, {}}, links});
    } else if (problem.isEmpty()) problem = applyValue(entry, next);
    error->setText(problem);
    error->setVisible(!problem.isEmpty());
    if (!inlineEdit && problem.isEmpty()) {
      if (host->accept) host->accept();
      QTimer::singleShot(0, this, &Inspector::refreshDraft);
    }
    inputChanged();
    return problem.isEmpty();
  };
  if (!inlineEdit) {
    const bool canErase = k.startsWith("license.") && entry.type != "file_ref";
    if (!canErase && (entry.type == "string" || entry.type == "text" || entry.type == "date" ||
        entry.type == "boolean" || entry.type == "file_ref" || entry.type == "enum" || entry.type == "multi_enum")) {
      auto* remove = button(tr("×"), name + "Clear", [this, host, entry] {
        auto problem = applyValue(entry, nullptr);
        if (problem.isEmpty()) host->cancel();
        else window->warn(problem);
      });
      remove->setFixedWidth(remove->sizeHint().height());
      remove->setAccessibleName(tr("Remove %1").arg(entry.title));
      remove->setFlat(true);
      remove->setToolTip(remove->accessibleName());
      auto* frame = new QFrame;
      frame->setFrameShape(QFrame::StyledPanel);
      auto* inside = new QHBoxLayout(frame);
      inside->setContentsMargins(0, 0, 0, 0);
      inside->setSpacing(0);
      layout->removeWidget(host->primary);
      inside->addWidget(host->primary, 1);
      inside->addWidget(remove, 0, Qt::AlignTop);
      layout->insertWidget(0, frame);
    }
  }
  if (inlineEdit) {
    auto* actions = line(layout);
    actions->addWidget(button(tr("Confirm"), "confirmRow", confirm));
    actions->addWidget(button(tr("Cancel"), "cancelRow", host->cancel));
  }
  key(host, Qt::Key_Escape, [host] { host->cancel(); });
  connect(qApp, &QApplication::focusChanged, host, [this, host, inlineEdit](QWidget* old, QWidget* next) {
    if (!next || !old || !host->isAncestorOf(old) || host->isAncestorOf(next) ||
        QApplication::activePopupWidget() || !host->isVisible()) return;
    if (inlineEdit) {
      if (dockInput == host) finishRow(true, false);
    } else if (windowInputs.value(host->field) == host) host->commit(false);
  });
  return host;
}

QString Inspector::editedAsset() const {
  return data.empty() ? QString() : q(data.at("asset").at("id").get<std::string>());
}
bool Inspector::hasInput() const {
  if (dockInput && dockInput->pending()) return true;
  for (auto* control : windowInputs)
    if (control->pending()) return true;
  return false;
}
bool Inspector::flushInputs() {
  // A form that can no longer be edited must not hold the selection or the window.
  if (!window->drafts->editable()) return true;
  for (auto* control : windowInputs)
    if (!control->commit(false)) {
      bringForward(control->window());
      control->focus();
      return false;
    }
  if (!dockInput) return true;
  finishRow(true, false);
  if (!dockInput) return true;
  // The panel may be hidden, and an unexplained refusal looks like a hang.
  for (auto* p = scroll->parentWidget(); p; p = p->parentWidget())
    if (auto* dock = qobject_cast<QDockWidget*>(p); dock && dock->isHidden()) dock->show();
  window->warn(tr("Details has a value that cannot be saved. Correct it or press Esc in that field."));
  return false;
}
void Inspector::inputChanged() {
  editorStatus();
  const bool canWrite = window->drafts->canWrite();
  window->actions.at("edit.write")->setEnabled(canWrite);
  if (auto* write = scroll->findChild<QPushButton*>("writeDetails"))
    write->setEnabled(canWrite && (hasInput() || window->drafts->changeCount(editedAsset())));
}

// Only carry unfinished edits forward. Clean controls take the new projection,
// including values changed by a write, discard, or another editing command.
std::function<void()> Inspector::rememberInputs() {
  auto* focus = QApplication::focusWidget();
  const auto name = focus && scroll->isAncestorOf(focus) ? focus->objectName() : QString();
  const int offset = scroll->verticalScrollBar()->value();
  QMap<QString, SavedInput> saved;
  for (auto* w : scroll->findChildren<QWidget*>()) {
    if (!w->property("inputBase").isValid()) continue;
    SavedInput state;
    if (modified(w)) state.value = displayed(w);
    if (auto* edit = qobject_cast<QLineEdit*>(w)) {
      state.position = edit->cursorPosition();
      state.anchor = !edit->hasSelectedText() ? state.position :
                     edit->selectionStart() == state.position ? edit->selectionEnd() : edit->selectionStart();
    } else if (auto* text = qobject_cast<QPlainTextEdit*>(w)) {
      state.position = text->textCursor().position();
      state.anchor = text->textCursor().anchor();
    }
    if (auto* error = scroll->findChild<QLabel*>(w->objectName() + "Error"); error && !error->isHidden())
      state.error = error->text();
    if (state.value.isValid() || w == focus || state.position != state.anchor || !state.error.isEmpty())
      saved.insert(w->objectName(), state);
  }
  auto* choices = scroll->findChild<QListWidget*>("tagChoices");
  const bool open = choices && !choices->isHidden();
  const auto selected = open && choices->currentItem() ? choices->currentItem()->data(Qt::UserRole) : QVariant{};
  auto* tree = scroll->findChild<QTreeWidget*>("categoryTree");
  const bool categories = tree && !tree->isHidden();
  return [this, saved, name, offset, open, selected, categories] {
    for (auto i = saved.cbegin(); i != saved.cend(); ++i) {
      auto* w = scroll->findChild<QWidget*>(i.key());
      if (!w) continue;
      if (i->value.isValid()) restoreValue(w, i->value);
      if (auto* edit = qobject_cast<QLineEdit*>(w)) {
        if (i.key() == "tagInput") {
          auto* list = scroll->findChild<QListWidget*>("tagChoices");
          if (list && !open) list->hide();
          for (int j = 0; list && j < list->count(); ++j)
            if (list->item(j)->data(Qt::UserRole) == selected) list->setCurrentRow(j);
        }
        const auto end = static_cast<int>(edit->text().size());
        const int start = std::min(i->anchor, end);
        edit->setSelection(start, std::min(i->position, end) - start);
      } else if (auto* text = qobject_cast<QPlainTextEdit*>(w)) {
        auto cursor = text->textCursor();
        const int last = text->document()->characterCount() - 1;
        cursor.setPosition(std::min(i->anchor, last));
        cursor.setPosition(std::min(i->position, last), QTextCursor::KeepAnchor);
        text->setTextCursor(cursor);
      }
      if (!i->error.isEmpty()) {
        if (auto* error = scroll->findChild<QLabel*>(i.key() + "Error")) {
          error->setText(i->error);
          error->show();
        }
      }
    }
    if (auto* paths = scroll->findChild<QTreeWidget*>("categoryTree")) paths->setVisible(categories);
    if (!name.isEmpty()) {
      if (auto* next = scroll->findChild<QWidget*>(name)) next->setFocus();
    }
    scroll->verticalScrollBar()->setValue(offset);
    inputChanged();
  };
}

struct MixedEdits {
  std::map<std::string, Request> actions;
};

void Inspector::selectionEditor(const Json& selection) {
  if (selection.is_null()) return;
  auto restoreInputs = std::exchange(restoreMixed, {});
  const auto& rows = selection.at("rows");
  auto* group = new QWidget;
  group->setObjectName("mixedEditor");
  auto* editSelection = window->actions.at("asset.bulk");
  group->setEnabled(editSelection->isEnabled());
  connect(editSelection, &QAction::enabledChanged, group, &QWidget::setEnabled);
  group->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Minimum);
  auto* box = new QVBoxLayout(group);
  box->setContentsMargins(0, 0, 0, 0);
  fields->addWidget(group);
  if (!mixed) mixed = std::make_shared<MixedEdits>();
  auto pending = mixed;
  auto* total = label(tr("0 of %1 will change").arg(rows.size()));
  total->setObjectName("selectionChanges");
  std::vector<std::string> ids;
  for (const auto& r : rows) ids.push_back(r.at("id").get<std::string>());
  auto* review = button(tr("Review Changes…"), "reviewChanges", [this, ids, pending] {
    app::WindowBulk request;
    request.ids = ids;
    for (const auto& [_, r] : pending->actions) {
      auto& part = request.action.empty() ? request : request.additional.emplace_back();
      part.action = r.group + "." + r.action;
      part.args = r.args;
      part.confirmed = true;
    }
    window->bulk->review(std::move(request), [this, pending] {
      // A cancelled plan never consumes its decisions. The selection may
      // already have changed while the writer was preparing the plan.
      if (mixed == pending) mixed.reset();
    });
  });
  review->setEnabled(false);
  auto* decisions = new QWidget;
  auto* staged = new QVBoxLayout(decisions);
  staged->setContentsMargins(0, 0, 0, 0);
  auto* refresh = new QAction(group);
  auto update = [=, this] {
    while (auto* item = staged->takeAt(0)) {
      item->widget()->hide();
      item->widget()->deleteLater();
      delete item;
    }
    bool estimate = false;
    std::set<std::string> changed;
    for (const auto& [id, r] : pending->actions) {
      if (r.group == "meta" || r.group == "suggestion") estimate = true;
      else for (const auto& entryRow : rows) {
        bool differs = false;
        if (r.group == "field") {
          auto name = r.args.at("field").get<std::string>();
          const auto& custom = entryRow.at("fields");
          if (r.action == "clear") differs = custom.contains(name);
          else {
            auto proposed = J(r.args.at("value"));
            if (proposed.is_array()) std::sort(proposed.begin(), proposed.end());
            differs = !custom.contains(name) || custom.at(name).at("value") != proposed ||
                      custom.at(name).value("unit", "") != r.args.value("unit", "");
          }
        } else {
          auto k = r.group == "tag" ? "tags" : "categories";
          differs = entryRow.at(k).contains(id.substr(id.find(':') + 1)) != (r.action == "add");
        }
        if (differs) changed.insert(entryRow.at("id").get<std::string>());
      }
      auto value = r.args.contains("value") ? display(J(r.args.at("value"))) : q(r.args.value("field", ""));
      if (r.group == "category") value = pathText(J(r.args.at("value")));
      if (r.group == "field") {
        for (const auto& def : window->drafts->definitions)
          if (def.at("id") == id) {
            value = display(def.at("name")) + (r.action == "clear" ? QString() : " · " + value);
            break;
          }
      }
      auto what = r.action == "add" ? tr("Add to Missing") : r.action == "remove" ? tr("Remove from All") :
                  r.action == "clear" ? tr("Clear") : r.action == "set" ? tr("Set") : q(r.action);
      if (r.group == "meta" && r.args.value("field", "") == "sources") {
        const auto op = r.args.contains("add") ? "add" : r.args.contains("remove") ? "remove" : "confirm";
        what = r.args.contains("add") ? tr("Add Source") : r.args.contains("remove") ? tr("Remove Source") : tr("Confirm Source");
        value = sourceText(J(r.args.at(op)));
      } else if (r.group == "meta") {
        for (auto op : {"add", "remove"}) if (r.args.contains(op)) {
          what = r.args.contains("add") ? tr("Add") : tr("Remove");
          value += " " + display(J(r.args.at(op)));
        }
      }
      auto* undo = new QPushButton(tr("%1 %2 · Undo").arg(what, value));
      undo->setObjectName("undoDecision");
      undo->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
      undo->setToolTip(undo->text().toHtmlEscaped());
      staged->addWidget(undo);
      QObject::connect(undo, &QPushButton::clicked, undo, [pending, id, refresh] {
        pending->actions.erase(id);
        refresh->trigger();
      });
    }
    total->setText(estimate ? tr("Up to %1 of %1 will change").arg(rows.size()) :
                              tr("%1 of %2 will change").arg(changed.size()).arg(rows.size()));
    review->setEnabled(!pending->actions.empty());
  };
  connect(refresh, &QAction::triggered, group, update);
  auto stage = [=](const std::string& id, Request r) {
    if (r.action == "keep") pending->actions.erase(id);
    else pending->actions[id] = std::move(r);
    refresh->trigger();
  };
  for (bool category : {false, true}) {
    const std::string k = category ? "categories" : "tags";
    box->addWidget(label(category ? tr("Categories") : tr("Tags")));
    std::map<std::string, std::pair<J, size_t>> counts;
    for (const auto& entryRow : rows)
      for (const auto& [id, value] : entryRow.at(k).items()) {
        auto& entry = counts[id];
        entry.first = value;
        ++entry.second;
      }
    Assign assign = [=](const J& v, bool add) {
      std::string id;
      if (category) id = v.dump();
      else {
        auto normalized = am::unicode::tag_search_key(v.get_ref<const std::string&>());
        if (!normalized) return;
        id = std::move(*normalized);
      }
      stage(k + ":" + id, {category ? "category" : "tag", add ? "add" : "remove", {}, {{"value", v}}, {}, {}});
    };
    J all = J::array();
    if (!category)
      for (const auto& t : window->drafts->choices.tags)
        if (auto it = counts.find(t.key); it != counts.end()) it->second.first = t.display;
    auto* chips = new ChipLayout(box, category);
    for (const auto& [id, entry] : counts) {
      auto v = entry.first;
      auto title = tr("%1 %2/%3").arg(category ? pathText(v) : display(v)).arg(entry.second).arg(rows.size());
      auto* entryRow = chipRow(chips);
      auto remove = [=] { assign(v, false); };
      if (entry.second != rows.size()) {
        auto* add = new AddMissing(title + tr(" + all"));
        add->setObjectName("addMissing");
        connect(add, &QPushButton::clicked, add, [=] { assign(v, true); });
        add->setAccessibleName(tr("%1 · Add to %2 missing assets").arg(title).arg(rows.size() - entry.second));
        add->setMinimumWidth(1);
        key(add, Qt::Key_Delete, remove);
        add->setToolTip(add->accessibleName().toHtmlEscaped());
        entryRow->addWidget(add, 1);
      } else {
        entryRow->addWidget(chipLabel(title, false, remove), 1);
        all.push_back(v);
      }
      bindManager(entryRow->itemAt(0)->widget(), category, v);
      chipAction(entryRow, tr("×"), "removeAll", tr("Remove %1 from all %2 assets").arg(title).arg(rows.size()), remove);
    }
    if (category) categoryTree(box, window->drafts->choices, all, assign);
    else tagInput(box, window->drafts->choices, assign);
  }
  for (const auto& name : {"authors", "license", "links"}) {
    const std::string field = name;
    const bool license = field == "license";
    box->addWidget(label(license ? tr("License") : field == "authors" ? tr("Authors") : tr("Links")));
    auto* edit = input(field == "links" ? tr("Source URL") : tr("Different values are not shown"), "bulk-" + q(field));
    box->addWidget(edit);
    auto* entryRow = line(box);
    for (bool add : {true, false}) {
      auto op = license ? (add ? tr("Set") : tr("Clear")) : (add ? tr("Add") : tr("Remove"));
      entryRow->addWidget(button(op, q(field) + op, [=] {
        auto value = edit->text().trimmed().toStdString();
        if (value.empty() && (!license || add)) return;
        Request r{"meta", license && !add ? "clear" : "set", {}, {{"field", field}}, {}, {}};
        if (field == "links") r.args[add ? "add" : "remove"] = {{"url", value}, {"rel", "source"}};
        else if (license && add) r.args["value"] = {{"name", value}};
        else if (!license) r.args[add ? "add" : "remove"] = {{"name", value}};
        stage(license ? field : field + ":" + value, r);
      }));
    }
  }
  box->addWidget(label(tr("Sources")));
  auto* source = new SourceInput(window->drafts, window->config.data.last_source_kind);
  source->setObjectName("bulkSource");
  box->addWidget(source);
  auto* reason = label({});
  reason->hide();
  box->addWidget(reason);
  auto* sourceActions = new ChipLayout(box, false);
  sourceActions->parentWidget()->setObjectName("sourceActions");
  for (std::string op : {"add", "remove", "confirm"}) {
    const auto title = op == "add" ? tr("Add Source") : op == "remove" ? tr("Remove Source") : tr("Confirm Source");
    auto* action = button(title, "source-" + q(op), [=] {
      const auto issue = source->validate();
      reason->setText(issue);
      reason->setVisible(!issue.isEmpty());
      if (!issue.isEmpty()) return;
      const auto triple = source->value();
      auto key = am::unicode::tag_search_key(triple.value("name", ""));
      if (!key) return;
      const auto id = J::array({triple.at("kind"), *key, triple.at("url")}).dump();
      stage("sources:" + id, {"meta", "set", {}, {{"field", "sources"}, {op, triple}}, {}, {}});
    });
    sourceActions->addWidget(action);
  }
  for (const auto& def : definitions(J::array(), window->drafts->definitions)) {
    auto id = def.at("id").get<std::string>();
    std::set<J> distinct;
    for (const auto& entryRow : rows) distinct.insert(entryRow.at("fields").value(id, J{}));
    auto title = display(def.at("name"));
    if (distinct.size() > 1) title += tr(" · Mixed (%1 values)").arg(distinct.size());
    typed(box, def, distinct.size() == 1 ? *distinct.begin() : J{}, title,
          [=](Request r) { stage(id, std::move(r)); return QString{}; }, distinct.size() > 1);
  }
  box->addWidget(label(tr("Suggestions")));
  auto* options = new QComboBox;
  options->setAccessibleName(tr("Suggestions"));
  options->addItem(tr("Keep"), "keep");
  options->addItem(tr("Confirm all"), "confirm");
  options->addItem(tr("Dismiss all"), "dismiss");
  options->addItem(tr("Record all rejections"), "reject");
  box->addWidget(options);
  if (auto i = pending->actions.find("suggestions"); i != pending->actions.end())
    options->setCurrentIndex(options->findData(q(i->second.action)));
  connect(refresh, &QAction::triggered, options, [=] {
    if (!pending->actions.contains("suggestions")) options->setCurrentIndex(0);
  });
  connect(options, &QComboBox::activated, options, [=] {
    stage("suggestions", {"suggestion", options->currentData().toString().toStdString(), {}, J::object(), {}, {}});
  });
  box->addWidget(decisions);
  box->addWidget(total);
  box->addWidget(review);
  refresh->trigger();
  if (restoreInputs) restoreInputs();
}

void Inspector::bindManager(QWidget* control, bool category, const nlohmann::json& value) {
  control->setContextMenuPolicy(Qt::CustomContextMenu);
  connect(control, &QWidget::customContextMenuRequested, control, [this, control, category, value](QPoint pos) {
    auto* menu = new QMenu(control);
    menu->setAttribute(Qt::WA_DeleteOnClose);
    if (category) window->manageMenu(menu, {}, value.get<std::vector<std::string>>());
    else window->manageMenu(menu, value.get<std::string>(), {});
    menu->popup(control->mapToGlobal(pos));
  });
}
