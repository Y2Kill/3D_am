#include "inspector.hpp"
#include "catalog.hpp"
#include "draft_queue.hpp"
#include "window.hpp"
#include "am/foundation/tag_key.hpp"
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
#include <QShortcut>
#include <QToolButton>
#include <QVBoxLayout>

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
void key(QWidget* w, int code, std::function<void()> fn) {
  auto* shortcut = new QShortcut(QKeySequence(code), w);
  shortcut->setContext(Qt::WidgetShortcut);
  QObject::connect(shortcut, &QShortcut::activated, w, std::move(fn));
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
void typed(QVBoxLayout* box, const J& def, J current, QString title, Send send, bool multiple = false) {
  auto id = def.at("id").get<std::string>();
  auto type = def.at("type").get<std::string>();
  auto name = "field-" + q(id);
  const J value = current.is_object() ? current.value("value", J{}) : J{};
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
    date->setDisplayFormat("yyyy-MM-dd");
    date->setDate(value.is_null() ? QDate::currentDate() : QDate::fromString(display(value), Qt::ISODate));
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
  key(control, Qt::Key_Return, apply);
}

using Assign = std::function<void(const J&, bool)>;
void tagInput(QVBoxLayout* box, const Values& choices, Assign assign) {
  auto* edit = input(Inspector::tr("Add tags"), "tagInput");
  box->addWidget(edit);
  auto* list = new QListWidget;
  list->setObjectName("tagChoices");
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
        if (!t.dictionary) title += Inspector::tr(" · not in dictionary");
        (new QListWidgetItem(title, list))->setData(Qt::UserRole, q(t.display));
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
                       (c.dictionary ? QString() : Inspector::tr(" · not in dictionary")));
  }
  for (const auto& c : current) add(c)->setCheckState(0, Qt::Checked);
  QObject::connect(filter, &QLineEdit::textChanged, tree, [=](QString text) {
    tree->show();
    for (const auto& [path, node] : nodes) {
      bool match = pathText(path).remove(" / ").contains(QString(text).remove('/'), Qt::CaseInsensitive) ||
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
  const auto source = data;
  const auto m = doc.at("asset").value("metadata", J::object());
  const auto base = source.at("asset").value("metadata", J::object());
  box->parentWidget()->setEnabled(canEdit());
  auto send = [this, source](Request r) {
    auto problem = window->drafts->add(source, std::move(r));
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
    textField(box, title("license", tr("License")), "inlineLicense", license.value("name", J{}),
              [=](QString s) {
                auto next = license;
                next["name"] = s.toStdString();
                set("license", next);
              }, [=] { set("license", nullptr); });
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
    const auto defs = definitions(doc.value("field_definitions", J::array()), window->drafts->definitions);
    if (defs.empty()) box->addWidget(label(tr("No custom fields")));
    for (const auto& def : defs) {
      const auto value = customValue(m, def.at("id"));
      typed(box, def, value, marked(display(def.at("name")), value != customValue(base, def.at("id"))), send);
    }
  }
}
