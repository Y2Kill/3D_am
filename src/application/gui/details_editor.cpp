#include "inspector.hpp"
#include "catalog.hpp"
#include "bulk_controller.hpp"
#include "draft_queue.hpp"
#include "window.hpp"
#include "am/foundation/tag_key.hpp"
#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDateEdit>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <map>
#include <memory>
#include <set>

namespace {
using J = nlohmann::json;
using Request = am::metadata::Request;
using Values = am::catalog::query::EditorValues;
using Send = std::function<void(Request)>;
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
  edit->setAccessibleName(name);
  edit->setPlaceholderText(name);
  edit->setMinimumWidth(0);
  key(edit, Qt::Key_Escape, [edit, value] { edit->setText(value); edit->setModified(false); });
  key(edit, Qt::Key_F2, [edit] { edit->selectAll(); });
  return edit;
}

void textField(QVBoxLayout* box, QString title, QString id, const J& value,
               std::function<void(QString)> save, std::function<void()> clear) {
  auto* edit = input(title, id, display(value));
  auto* l = label(title);
  l->setBuddy(edit);
  box->addWidget(l);
  auto* row = line(box);
  row->addWidget(edit);
  auto* remove = button(Inspector::tr("Clear"), id + "Clear", clear);
  remove->setEnabled(!value.is_null());
  remove->setAccessibleName(Inspector::tr("Clear %1").arg(title));
  row->addWidget(remove);
  QObject::connect(edit, &QLineEdit::editingFinished, edit, [=] {
    if (edit->isModified() && QApplication::focusWidget() != remove) {
      edit->setModified(false);
      save(edit->text());
    }
  });
}

// Built-in field values are JSON strings except for booleans and multi-choice arrays.
// Clearing is a separate action so zero, false and empty text can all be set.
void typed(QVBoxLayout* box, const J& def, J current, QString title, Send send, bool multiple = false, bool mixed = false) {
  auto id = def.at("id").get<std::string>();
  auto type = def.at("type").get<std::string>();
  auto name = "field-" + q(id);
  const J value = current.is_object() ? current.value("value", J{}) : J{};
  if (current.is_null() && !mixed) title += " · " + Inspector::tr("No value");
  box->addWidget(label(title));
  auto make = [=](std::string action) {
    return Request{"field", std::move(action), {}, {{"field", id}}, {}, {}};
  };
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
    } else for (const auto& v : def.at("options"))
      choice->addItem(display(v.at("label")), display(v.at("id")));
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
      auto* item = new QListWidgetItem(display(v.at("label")), list);
      item->setData(Qt::UserRole, display(v.at("id")));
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
  box->addWidget(control);
  if (def.contains("dimension") || current.contains("unit")) {
    unit = input(Inspector::tr("Unit"), name + "Unit", current.contains("unit") ? display(current.at("unit")) : QString());
    box->addWidget(unit);
  }
  auto* row = line(box);
  auto apply = [=] {
    auto v = read();
    auto r = make(v.is_null() ? "clear" : "set");
    if (!v.is_null()) r.args["value"] = v;
    if (!v.is_null() && unit && !unit->text().isEmpty()) r.args["unit"] = unit->text().toStdString();
    send(r);
  };
  if (multiple) row->addWidget(button(Inspector::tr("Keep"), name + "Keep", [=] { send(make("keep")); }));
  row->addWidget(button(Inspector::tr("Set"), name + "Set", apply));
  row->addWidget(button(Inspector::tr("Clear"), name + "Clear", [=] { send(make("clear")); }));
  if (auto* edit = qobject_cast<QLineEdit*>(control))
    QObject::connect(edit, &QLineEdit::returnPressed, edit, apply);
  else key(control, Qt::Key_Return, apply);
  if (unit) QObject::connect(unit, &QLineEdit::returnPressed, unit, apply);
}

using Assign = std::function<void(const J&, bool)>;
void tagInput(QVBoxLayout* box, const Values& choices, Assign assign) {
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
  QObject::connect(edit, &QLineEdit::textEdited, edit, [=, &choices](QString raw) {
    if (raw.contains(',') || raw.contains('\n') || raw.contains('\r')) {
      submit(raw);
      return;
    }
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
    assign(item->data(Qt::UserRole).toString().toStdString(), true);
    list->hide();
    edit->clear();
    edit->setFocus();
  };
  QObject::connect(list, &QListWidget::itemClicked, list, choose);
  key(list, Qt::Key_Return, [=] { if (list->currentItem()) choose(list->currentItem()); });
  key(edit, Qt::Key_Down, [=] { if (list->isVisible()) { list->setCurrentRow(0); list->setFocus(); } });
  QObject::connect(edit, &QLineEdit::textChanged, list, [=](QString v) { if (v.isEmpty()) list->hide(); });
}

void categoryTree(QVBoxLayout* box, const Values& choices, const J& current, Assign assign) {
  auto* filter = input(Inspector::tr("Search category paths"), "categorySearch");
  auto* tree = new QTreeWidget;
  tree->setHeaderHidden(true);
  tree->setObjectName("categoryTree");
  tree->setAccessibleName(Inspector::tr("Category paths"));
  tree->setMinimumWidth(0);
  tree->setMaximumHeight(filter->sizeHint().height() * 7);
  auto* toggle = button(Inspector::tr("Choose categories…"), "chooseCategory", [=] {
    tree->setVisible(tree->isHidden());
    if (tree->isVisible()) tree->setFocus();
  });
  box->addWidget(toggle);
  box->addWidget(filter);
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

void chip(QVBoxLayout* box, QString title, bool removed, bool added, std::function<void()> act) {
  auto* row = line(box);
  auto* l = label(added ? Inspector::tr("%1 · Added").arg(title) : title);
  auto font = l->font();
  font.setStrikeOut(removed);
  l->setFont(font);
  l->setBackgroundRole(QPalette::AlternateBase);
  l->setAutoFillBackground(true);
  l->setMargin(3);
  l->setFocusPolicy(Qt::StrongFocus);
  l->setAccessibleName(removed ? Inspector::tr("%1 · Removed").arg(title) : l->text());
  row->addWidget(l, 1);
  auto* b = button(removed || added ? Inspector::tr("Undo") : Inspector::tr("×"), "chipAction", act);
  b->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Preferred);
  b->setAccessibleName(removed || added ? Inspector::tr("Undo %1").arg(title) : Inspector::tr("Remove %1").arg(title));
  row->addWidget(b);
  key(l, Qt::Key_Delete, act);
  key(b, Qt::Key_Delete, act);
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

void Inspector::editorSection(QVBoxLayout* box, const Json& doc, const QString& section) {
  const auto source = std::make_shared<const J>(data);
  const auto m = doc.at("asset").value("metadata", J::object());
  const auto base = source->at("asset").value("metadata", J::object());
  box->parentWidget()->setEnabled(canEdit());
  auto send = [this, source](Request r) {
    auto problem = window->drafts->add(*source, std::move(r));
    if (!problem.isEmpty()) window->warn(problem);
  };
  auto title = [&](const std::string& f, QString name) {
    return marked(name, m.value(f, J{}) != base.value(f, J{}));
  };
  auto set = [=](std::string f, J value) {
    Request r{"meta", value.is_null() ? "clear" : "set", {}, {{"field", f}}, {}, {}};
    if (!value.is_null()) r.args["value"] = value;
    send(r);
  };
  if (section == "main") {
    box->parentWidget()->setObjectName("mainEditor");
    textField(box, title("title", tr("Title")), "inlineTitle", m.value("title", J{}),
              [=](QString s) { set("title", s.toStdString()); }, [=] { set("title", nullptr); });
    const auto description = title("description", tr("Description"));
    box->addWidget(label(description));
    auto* text = new QPlainTextEdit;
    text->setObjectName("inlineDescription");
    text->setAccessibleName(description);
    text->setTabChangesFocus(true);
    text->setMaximumHeight(text->fontMetrics().height() * 5);
    const auto before = q(m.value("description", ""));
    text->setPlainText(before);
    box->addWidget(text);
    auto apply = [=] { set("description", text->toPlainText().toStdString()); };
    key(text, Qt::Key_F2, [text] { text->selectAll(); });
    key(text, Qt::Key_Return, apply);
    key(text, Qt::Key_Escape, [=] { text->setPlainText(before); });
    auto* actions = line(box);
    actions->addWidget(button(tr("Set"), "descriptionSet", apply));
    actions->addWidget(button(tr("Clear"), "descriptionClear", [=] { set("description", nullptr); }));
    const auto authors = m.value("authors", J::array());
    box->addWidget(label(title("authors", tr("Authors"))));
    for (size_t i = 0; i < authors.size(); ++i) {
      const auto& author = authors[i];
      textField(box, tr("Name"), "author-" + QString::number(i), author.value("name", J{}), [=](QString s) {
        auto next = authors;
        next[i]["name"] = s.toStdString();
        set("authors", next);
      }, [=] {
        auto next = authors;
        next.erase(i);
        set("authors", next.empty() ? J(nullptr) : next);
      });
      if (author.contains("role")) box->addWidget(label(display(author.at("role"))));
    }
    auto* author = input(tr("Add author"), "addAuthor");
    box->addWidget(author);
    connect(author, &QLineEdit::returnPressed, author, [=] {
      if (author->text().trimmed().isEmpty()) return;
      auto next = authors;
      next.push_back({{"name", author->text().toStdString()}});
      set("authors", next);
    });
    const auto license = m.value("license", J::object());
    auto* group = new QWidget;
    group->setObjectName("licenseEditor");
    auto* licenseBox = new QVBoxLayout(group);
    licenseBox->setContentsMargins(0, 0, 0, 0);
    box->addWidget(group);
    textField(licenseBox, title("license", tr("License")), "inlineLicense", license.value("name", J{}),
              [=](QString s) {
                if (s.toStdString() != license.value("name", ""))
                  set("license", {{"name", s.toStdString()}});
              }, [=] { set("license", nullptr); });
    if (license.size() > license.count("name")) {
      auto* warning = label(tr("Changing the name removes the details below. Use Edit details… to edit the full license."));
      warning->setObjectName("licenseWarning");
      licenseBox->addWidget(warning);
      for (const auto& [k, v] : license.items()) {
        if (k == "name") continue;
        const auto value = k == "file_ref" ? originalName(display(v)) : display(v);
        auto* detail = label(q(k) + " · " + value);
        detail->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
        licenseBox->addWidget(detail);
      }
    }
  } else if (section == "classification") {
    box->parentWidget()->setObjectName("classificationEditor");
    for (bool category : {false, true}) {
      const std::string f = category ? "categories" : "tags";
      box->addWidget(label(title(f, category ? tr("Categories") : tr("Tags"))));
      auto entries = [&](const auto& meta) {
        J list = J::array();
        for (const auto& v : meta.value(f, J::array())) list.push_back(category ? v.at("path") : v);
        return list;
      };
      const auto original = entries(base), current = entries(m);
      Assign assign = [=](const J& value, bool add) {
        send({category ? "category" : "tag", add ? "add" : "remove", {}, {{"value", value}}, {}, {}});
      };
      auto contains = [](const J& list, const J& v) { return std::find(list.begin(), list.end(), v) != list.end(); };
      auto all = original;
      for (const auto& v : current) if (!contains(original, v)) all.push_back(v);
      for (const auto& v : all) {
        const bool removed = !contains(current, v);
        chip(box, category ? pathText(v) : display(v), removed, !contains(original, v), [=] { assign(v, removed); });
      }
      if (category) categoryTree(box, window->drafts->choices, current, assign);
      else tagInput(box, window->drafts->choices, assign);
    }
  } else {
    box->parentWidget()->setObjectName("fieldsEditor");
    const auto defs = definitions(doc.value("field_definitions", J::array()), window->drafts->definitions);
    if (defs.empty()) box->addWidget(label(tr("No custom fields")));
    for (const auto& def : defs) {
      const auto value = customValue(m, def.at("id"));
      typed(box, def, value, marked(display(def.at("name")), value != customValue(base, def.at("id"))), send);
    }
  }
}

void Inspector::selectionEditor(const Json& selection) {
  if (selection.is_null()) return;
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
  using Decisions = std::map<std::string, Request>;
  auto pending = std::make_shared<Decisions>();
  auto* total = label(tr("0 of %1 will change").arg(rows.size()));
  total->setObjectName("selectionChanges");
  std::vector<std::string> ids;
  for (const auto& r : rows) ids.push_back(r.at("id").get<std::string>());
  auto* review = button(tr("Review changes…"), "reviewChanges", [this, ids, pending] {
    app::WindowBulk request;
    request.ids = ids;
    for (const auto& [_, r] : *pending) {
      auto& part = request.action.empty() ? request : request.additional.emplace_back();
      part.action = r.group + "." + r.action;
      part.args = r.args;
      part.confirmed = true;
    }
    window->bulk->review(std::move(request));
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
    for (const auto& [id, r] : *pending) {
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
      auto what = r.action == "add" ? tr("Add to missing") : r.action == "remove" ? tr("Remove from all") :
                  r.action == "clear" ? tr("Clear") : r.action == "set" ? tr("Set") : q(r.action);
      if (r.group == "meta") {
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
        pending->erase(id);
        refresh->trigger();
      });
    }
    total->setText(estimate ? tr("Up to %1 of %1 will change").arg(rows.size()) :
                              tr("%1 of %2 will change").arg(changed.size()).arg(rows.size()));
    review->setEnabled(!pending->empty());
  };
  connect(refresh, &QAction::triggered, group, update);
  auto stage = [=](const std::string& id, Request r) {
    if (r.action == "keep") pending->erase(id);
    else (*pending)[id] = std::move(r);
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
    for (const auto& [id, entry] : counts) {
      auto v = entry.first;
      auto title = tr("%1 %2/%3").arg(category ? pathText(v) : display(v)).arg(entry.second).arg(rows.size());
      auto* entryRow = line(box);
      if (entry.second != rows.size()) {
        auto* add = button(title + tr(" + all"), "addMissing", [=] { assign(v, true); });
        add->setAccessibleName(tr("%1 · Add to %2 missing assets").arg(title).arg(rows.size() - entry.second));
        add->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        add->setToolTip(add->accessibleName().toHtmlEscaped());
        entryRow->addWidget(add, 1);
      } else {
        entryRow->addWidget(label(title), 1);
        all.push_back(v);
      }
      auto* remove = button(tr("×"), "removeAll", [=] { assign(v, false); });
      remove->setAccessibleName(tr("Remove %1 from all %2 assets").arg(title).arg(rows.size()));
      remove->setToolTip(remove->accessibleName().toHtmlEscaped());
      key(remove, Qt::Key_Delete, [=] { assign(v, false); });
      entryRow->addWidget(remove);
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
  for (const auto& def : definitions(J::array(), window->drafts->definitions)) {
    auto id = def.at("id").get<std::string>();
    std::set<J> distinct;
    for (const auto& entryRow : rows) distinct.insert(entryRow.at("fields").value(id, J{}));
    auto title = display(def.at("name"));
    if (distinct.size() > 1) title += tr(" · Mixed (%1 values)").arg(distinct.size());
    typed(box, def, distinct.size() == 1 ? *distinct.begin() : J{}, title,
          [=](Request r) { stage(id, std::move(r)); }, true, distinct.size() > 1);
  }
  box->addWidget(label(tr("Suggestions")));
  auto* options = new QComboBox;
  options->setAccessibleName(tr("Suggestions"));
  options->addItem(tr("Keep"), "keep");
  options->addItem(tr("Confirm all"), "confirm");
  options->addItem(tr("Dismiss all"), "dismiss");
  options->addItem(tr("Record all rejections"), "reject");
  box->addWidget(options);
  connect(options, &QComboBox::activated, options, [=] {
    stage("suggestions", {"suggestion", options->currentData().toString().toStdString(), {}, J::object(), {}, {}});
  });
  box->addWidget(decisions);
  box->addWidget(total);
  box->addWidget(review);
}
