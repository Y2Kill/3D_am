#include "edit_form.hpp"
#include "inspector.hpp"
#include "source_input.hpp"
#include "tag_manager.hpp"
#include "draft_queue.hpp"
#include "window.hpp"

#include <QComboBox>
#include <QCompleter>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QRegularExpression>
#include <QStandardItemModel>
#include <QScrollArea>
#include <QTimer>
#include <set>

namespace {
using J = nlohmann::json;
using Path = rules::Path;
QString q(const std::string& value) { return QString::fromStdString(value); }
QString pathName(const Path& path) {
  QStringList parts;
  for (const auto& part : path) parts << q(part);
  return parts.join(" / ");
}

QPushButton* button(QString name, QString title) {
  auto* b = new QPushButton(title);
  b->setObjectName(name);
  b->setAutoDefault(false);
  b->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
  return b;
}

void fit(rules::Form& form) {
  form.rows->invalidate();
  form.layout()->activate();
  rules::sizeToContents(form);
  // Qt posts the new minimum size after replacing multiline controls.
  QTimer::singleShot(0, &form, [&form] {
    form.rows->invalidate();
    form.layout()->activate();
    rules::sizeToContents(form);
  });
}

// The displayed path is ambiguous when a segment contains a slash.
// Keep the chosen segments even when two paths have identical labels.
struct Category {
  QLineEdit* edit = nullptr;
  QLabel* preview = nullptr;
  QScrollArea* extra = nullptr;
  Path base;
  bool resolved = true;
  std::vector<Path> paths{{}};
  QStringList labels{QString()};
  Path value() const {
    Path result = base;
    if (resolved && !extra->isHidden())
      for (auto* level : extra->findChildren<QLineEdit*>())
        if (!level->text().isEmpty()) result.push_back(level->text().toStdString());
    return resolved ? result : Path{};
  }
  void update() {
    preview->setText(pathName(value()));
    preview->setVisible(!extra->isHidden() && !preview->text().isEmpty());
  }
  void level() {
    auto* name = new QLineEdit;
    name->setAccessibleName(Inspector::tr("New subcategory"));
    name->setPlaceholderText(name->accessibleName());
    name->setObjectName("newLevel");
    auto* layout = static_cast<QVBoxLayout*>(extra->widget()->layout());
    auto* previous = layout->count() == 1 ? nullptr : layout->itemAt(layout->count() - 2)->widget();
    layout->insertWidget(layout->count() - 1, name);
    const int height = layout->count() * (name->sizeHint().height() + rules::gap) - rules::gap;
    extra->setFixedHeight(qMin(height, extra->screen()->availableGeometry().height() / 4));
    if (previous) QWidget::setTabOrder(previous, name);
    QObject::connect(name, &QLineEdit::textChanged, name, [this] { update(); });
    QWidget::setTabOrder(name, layout->itemAt(layout->count() - 1)->widget());
    name->setFocus();
  }
  QWidget* make(rules::Form& form, DraftQueue* drafts, QString title, QString id) {
    auto* group = new QWidget;
    auto* box = new QVBoxLayout(group);
    rules::applySpacing(box, 0);
    auto* line = new QHBoxLayout;
    box->addLayout(line);
    edit = new QLineEdit;
    edit->setObjectName(id);
    edit->setAccessibleName(title);
    line->addWidget(edit, 1);
    auto* choose = button("chooseCategory", Inspector::tr("Choose…"));
    choose->setAccessibleName(Inspector::tr("Choose %1").arg(title));
    line->addWidget(choose);
    auto* more = button("categoryOptions", Inspector::tr("More Options"));
    more->setCheckable(true);
    box->addWidget(more);
    extra = new QScrollArea;
    extra->setFrameShape(QFrame::NoFrame);
    extra->setWidgetResizable(true);
    extra->setWidget(new QWidget);
    extra->setFocusPolicy(Qt::NoFocus);
    extra->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    extra->hide();
    auto* levels = new QVBoxLayout(extra->widget());
    rules::applySpacing(levels, 0);
    auto* add = button("addLevel", Inspector::tr("Add Level"));
    levels->addWidget(add);
    level();
    box->addWidget(extra);
    preview = new QLabel;
    preview->setTextFormat(Qt::PlainText);
    preview->setWordWrap(true);
    box->addWidget(preview);
    update();
    std::set<Path> all;
    for (const auto& item : drafts->choices.categories) {
      Path path;
      for (const auto& segment : item.path) {
        path.push_back(segment);
        all.insert(path);
      }
    }
    for (const auto& path : all) {
      paths.push_back(path);
      labels << pathName(path);
    }
    auto* matches = new QCompleter(labels.mid(1), edit);
    matches->setCaseSensitivity(Qt::CaseInsensitive);
    matches->setFilterMode(Qt::MatchContains);
    edit->setCompleter(matches);
    QObject::connect(edit, &QLineEdit::textChanged, group, [this](QString text) {
      resolved = labels.count(text) == 1;
      if (resolved) base = paths[labels.indexOf(text)];
      update();
    });
    QObject::connect(choose, &QPushButton::clicked, group, [this, &form, title] {
      auto choices = labels;
      choices[0] = TagManager::tr("Top level");
      const int index = rules::pickCategory(form, "bulkCategoryPicker", title, paths, choices, base,
                                           Inspector::tr("Choose Category"), Inspector::tr("Choose"));
      if (index < 0) return;
      edit->setText(labels.at(index));
      base = paths[index];
      resolved = true;
      update();
    });
    QObject::connect(more, &QPushButton::toggled, group, [this, &form](bool on) {
      extra->setVisible(on);
      update();
      fit(form);
    });
    QObject::connect(add, &QPushButton::clicked, group, [this, &form] {
      level();
      fit(form);
      QTimer::singleShot(0, extra, [this] {
        if (auto* focused = extra->focusWidget()) extra->ensureWidgetVisible(focused);
      });
    });
    return group;
  }
};

class EditAssets {
  rules::Form form;
  QComboBox *field = new QComboBox, *action = new QComboBox;
  QFormLayout* rows = form.rows;
  DraftQueue* drafts;
  std::string preferred;
  J definitions;
  Category from, to;
  std::function<void()> refresh;
  std::function<bool(am::metadata::Request&)> collect;
  am::metadata::Request request;

  std::string op() const { return action->currentData().toString().toStdString(); }
  bool fail(QString message, QWidget* input) {
    form.fail(message, input);
    return false;
  }
  void option(QWidget* input, QString title) {
    auto* toggle = button("moreOptions", Inspector::tr("More Options"));
    toggle->setCheckable(true);
    rows->addRow(toggle);
    rows->addRow(title, input);
    rows->setRowVisible(input, false);
    input->setAccessibleName(title);
    QObject::connect(toggle, &QPushButton::toggled, input, [this, input](bool on) {
      rows->setRowVisible(input, on);
      fit(form);
    });
  }
  QLineEdit* tag(QString id, QString title) {
    auto* edit = form.input(id, title);
    edit->setAccessibleName(title);
    auto* matches = new QCompleter(drafts->tags, edit);
    matches->setCaseSensitivity(Qt::CaseInsensitive);
    matches->setFilterMode(Qt::MatchContains);
    edit->setCompleter(matches);
    return edit;
  }
  void listField(bool category) {
    action->addItem(Inspector::tr("Add"), "add");
    action->addItem(Inspector::tr("Remove"), "remove");
    action->addItem(Inspector::tr("Replace One"), "replace_item");
    action->addItem(Inspector::tr("Replace All"), "replace");
    const auto title = category ? Inspector::tr("Category") : Inspector::tr("Tag");
    auto* first = category ? from.make(form, drafts, title, "bulkCategory") : static_cast<QWidget*>(tag("editValue", title));
    if (category) rows->addRow(title, first);
    auto* second = category ? to.make(form, drafts, Inspector::tr("With"), "withCategory") :
                              static_cast<QWidget*>(tag("replacement", Inspector::tr("With")));
    if (category) rows->addRow(Inspector::tr("With"), second);
    auto* items = new QListWidget;
    items->setObjectName("replacementList");
    items->setAccessibleName(Inspector::tr("New list"));
    items->setMinimumHeight(items->fontMetrics().height() * 4);
    items->setMaximumHeight(items->fontMetrics().height() * 6);
    auto* add = button("appendValue", category ? Inspector::tr("Add Category") : Inspector::tr("Add Tag"));
    auto* remove = button("removeValue", Inspector::tr("Remove"));
    auto* empty = new QLabel(Inspector::tr("An empty list removes all values."));
    empty->setWordWrap(true);
    rows->addRow(add);
    rows->addRow(items);
    rows->addRow(remove);
    rows->addRow(empty);
    auto read = [=, this](bool next) -> J {
      if (category) {
        auto& path = next ? to : from;
        if (path.value().empty()) {
          fail(Inspector::tr("Choose a category or add a level."), path.edit);
          return nullptr;
        }
        return path.value();
      }
      auto* edit = static_cast<QLineEdit*>(next ? second : first);
      const auto value = edit->text();
      const bool existing = !next && (op() == "remove" || op() == "replace_item") && drafts->tags.contains(value);
      if (!existing && (value.trimmed().isEmpty() || value.contains('\n') || value.contains('\r'))) {
        fail(Inspector::tr("Enter a tag."), edit);
        return nullptr;
      }
      return value.toStdString();
    };
    auto append = [=, this] {
      auto v = read(false);
      if (v.is_null()) return false;
      const auto key = QByteArray::fromStdString(v.dump());
      for (int i = 0; i < items->count(); ++i)
        if (items->item(i)->data(Qt::UserRole).toByteArray() == key)
          return fail(Inspector::tr("Already in the list."), first);
      auto* item = new QListWidgetItem(category ? pathName(from.value()) : q(v.get<std::string>()), items);
      item->setData(Qt::UserRole, key);
      items->setCurrentItem(item);
      if (category) {
        from.edit->clear();
        for (auto* level : from.extra->findChildren<QLineEdit*>()) level->clear();
      } else static_cast<QLineEdit*>(first)->clear();
      refresh();
      return true;
    };
    QObject::connect(add, &QPushButton::clicked, items, append);
    QObject::connect(remove, &QPushButton::clicked, items, [this, items] {
      delete items->takeItem(items->currentRow());
      refresh();
    });
    refresh = [=, this] {
      const bool one = op() == "replace_item", list = op() == "replace";
      static_cast<QLabel*>(rows->labelForField(first))->setText(one ? Inspector::tr("Replace") : title);
      rows->setRowVisible(second, one);
      rows->setRowVisible(add, list);
      rows->setRowVisible(items, list && items->count());
      rows->setRowVisible(remove, list && items->count());
      rows->setRowVisible(empty, list && !items->count());
      form.error->hide();
      fit(form);
    };
    collect = [=, this](am::metadata::Request& r) {
      r.group = category ? "category" : "tag";
      if (op() == "replace") {
        bool pending = category ? !from.edit->text().isEmpty() || !from.value().empty()
                                : !static_cast<QLineEdit*>(first)->text().isEmpty();
        if (pending && !append()) return false;
        J values = J::array();
        for (int i = 0; i < items->count(); ++i)
          values.push_back(J::parse(items->item(i)->data(Qt::UserRole).toByteArray().toStdString()));
        r.args["value"] = values;
      } else {
        auto value = read(false);
        if (value.is_null()) return false;
        r.args["value"] = value;
        if (op() == "replace_item") {
          auto replacement = read(true);
          if (replacement.is_null()) return false;
          r.action = "replace";
          r.args["to"] = replacement;
        }
      }
      return true;
    };
  }
  void pairField(bool author) {
    action->addItem(Inspector::tr("Add"), "add");
    action->addItem(Inspector::tr("Remove"), "remove");
    auto* first = form.input("editValue", author ? Inspector::tr("Name") : Inspector::tr("URL"));
    QLineEdit *role = nullptr, *id = nullptr;
    QComboBox* relation = nullptr;
    if (author) {
      role = form.input("authorRole", Inspector::tr("Role"));
      id = new QLineEdit;
      id->setObjectName("authorId");
      option(id, Inspector::tr("Author ID"));
    } else {
      relation = new QComboBox;
      relation->setObjectName("linkRelation");
      relation->setEditable(true);
      relation->addItems({"source", "homepage", "documentation", "download", "license", "author",
                          "publisher", "mirror", "related", "preview"});
      rows->addRow(Inspector::tr("Relation"), relation);
    }
    collect = [=, this](am::metadata::Request& r) {
      J item;
      if (author) {
        if (first->text().isEmpty()) return fail(Inspector::tr("Enter a name."), first);
        item["name"] = first->text().toStdString();
        if (!role->text().isEmpty()) item["role"] = role->text().toStdString();
        if (!id->text().isEmpty()) {
          static const QRegularExpression uuid("^[0-9a-f]{8}-[0-9a-f]{4}-4[0-9a-f]{3}-[89ab][0-9a-f]{3}-[0-9a-f]{12}$");
          if (!uuid.match(id->text()).hasMatch()) return fail(Inspector::tr("Enter a UUIDv4."), id);
          item["id"] = id->text().toStdString();
        }
      } else {
        auto url = first->text().trimmed().toStdString();
        auto problem = validateInput({}, "url", url, nullptr);
        if (!problem.isEmpty()) return fail(problem, first);
        if (!validRelation(relation->currentText())) return fail(Inspector::tr("Enter a valid relation key."), relation);
        item = {{"url", url}, {"rel", relation->currentText().toStdString()}};
      }
      r.args[r.action] = item;
      r.action = "set";
      return true;
    };
  }
  void setField(const std::string& key) {
    action->addItem(Inspector::tr("Set"), "set");
    action->addItem(Inspector::tr("Clear"), "clear");
    if (key == "license") {
      auto* name = form.input("licenseName", Inspector::tr("Name"));
      auto* spdx = form.input("licenseSpdx", Inspector::tr("SPDX"));
      auto* url = form.input("licenseUrl", Inspector::tr("URL"));
      auto* notice = new QPlainTextEdit;
      notice->setObjectName("licenseNotice");
      notice->setMaximumHeight(notice->fontMetrics().height() * 5);
      notice->setTabChangesFocus(true);
      rows->addRow(Inspector::tr("Notice"), notice);
      collect = [=, this](am::metadata::Request& r) {
        if (op() == "clear") return true;
        J license = J::object();
        if (!name->text().isEmpty()) license["name"] = name->text().toStdString();
        if (!spdx->text().isEmpty()) license["spdx"] = spdx->text().toStdString();
        if (!notice->toPlainText().isEmpty()) license["notice"] = notice->toPlainText().toStdString();
        if (!url->text().isEmpty()) {
          license["url"] = url->text().toStdString();
          auto problem = validateInput({}, "url", license.at("url"), nullptr);
          if (!problem.isEmpty()) return fail(problem, url);
        }
        if (license.empty()) return fail(Inspector::tr("Enter at least one license detail."), name);
        r.args["value"] = license;
        return true;
      };
      return;
    }
    const auto def = definitions.at(key);
    const auto type = def.value("type", "");
    if (type == "file_ref") {
      auto reason = Inspector::tr("Files belong to one asset. Use Edit Details.");
      action->setItemData(0, reason, Qt::ToolTipRole);
      static_cast<QStandardItemModel*>(action->model())->item(0)->setEnabled(false);
      action->setCurrentIndex(1);
      action->setToolTip(reason);
      collect = [this](auto& r) { r.group = "field"; return op() == "clear"; };
      return;
    }
    auto* box = new QWidget;
    auto* layout = new QVBoxLayout(box);
    rules::applySpacing(layout, 0);
    rows->addRow(Inspector::tr("Value"), box);
    auto input = bulkScalar(layout, q(def.value("name", "")), def);
    static_cast<QLabel*>(rows->labelForField(box))->setBuddy(input.control);
    if (type == "integer" || type == "decimal") {
      if (input.unit) layout->removeWidget(input.unit);
      else input.unit = new QLineEdit;
      input.unit->setObjectName("editUnit");
      const auto dim = def.value("dimension", "");
      if (!dim.empty() && dim != "dimensionless") rows->addRow(Inspector::tr("Unit"), input.unit);
      else option(input.unit, Inspector::tr("Unit"));
    }
    collect = [=, this](am::metadata::Request& r) {
      r.group = "field";
      if (op() == "clear") return true;
      const auto value = input.read();
      if (value.is_null()) return fail(Inspector::tr("Choose a value."), input.control);
      auto problem = validateInput(def, type, value, input.unit);
      if (type == "datetime" && !q(value.get<std::string>()).endsWith('Z'))
        problem = Inspector::tr("Enter a UTC timestamp such as 2026-01-01T12:30:00Z.");
      if (!problem.isEmpty()) return fail(problem, problem == Inspector::tr("Enter a unit.") ? input.unit : input.control);
      r.args["value"] = value;
      if (input.unit && !input.unit->text().isEmpty()) r.args["unit"] = input.unit->text().toStdString();
      return true;
    };
  }
  void choose() {
    QSignalBlocker block(action);
    action->clear();
    action->setToolTip({});
    if (rows->indexOf(form.error) >= 0) {
      delete rows->takeRow(form.error).fieldItem;
      static_cast<QVBoxLayout*>(form.layout())->insertWidget(1, form.error);
    }
    while (rows->rowCount() > 2) rows->removeRow(2);
    refresh = {};
    const auto key = field->currentData().toString().toStdString();
    if (key == "tags" || key == "categories") {
      from = {};
      to = {};
      listField(key == "categories");
    } else if (key == "authors" || key == "links") pairField(key == "authors");
    else if (key == "sources") {
      action->addItem(Inspector::tr("Add Source"), "add");
      action->addItem(Inspector::tr("Remove Source"), "remove");
      action->addItem(Inspector::tr("Confirm Source"), "confirm");
      auto* source = new SourceInput(drafts, preferred);
      source->setObjectName("bulkSource");
      rows->addRow(source);
      collect = [this, source](am::metadata::Request& r) {
        auto issue = source->validate();
        if (!issue.isEmpty()) return fail(issue, source->name);
        r.args[r.action] = source->value();
        r.action = "set";
        return true;
      };
    } else if (key == "suggestion") {
      action->addItem(Inspector::tr("Confirm All"), "confirm");
      action->addItem(Inspector::tr("Dismiss All"), "dismiss");
      action->addItem(Inspector::tr("Record All Rejections"), "reject");
      collect = [](auto& r) { r.group = "suggestion"; return true; };
    } else setField(key);
    // Rebuild the Tab chain after replacing a field's controls. The footer
    // belongs after the last input, regardless of QObject creation order.
    QWidget* previous = action;
    QWidget::setTabOrder(field, action);
    for (int i = 2; i < rows->rowCount(); ++i) {
      auto* item = rows->itemAt(i, QFormLayout::FieldRole);
      if (!item || !item->widget()) continue;
      auto* host = item->widget();
      QList<QWidget*> controls{host};
      controls.append(host->findChildren<QWidget*>());
      // Add Level exists before the inputs it appends, but follows them in Tab order.
      if (auto* add = host->findChild<QPushButton*>("addLevel")) {
        controls.removeAll(add);
        controls.append(add);
      }
      for (auto* widget : controls) {
        if (!(widget->focusPolicy() & Qt::TabFocus) || widget->window() != &form) continue;
        QWidget::setTabOrder(previous, widget);
        previous = widget;
      }
    }
    QWidget::setTabOrder(previous, form.submit);
    QWidget::setTabOrder(form.submit, form.findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Cancel));
    update();
  }
  void update() {
    form.error->hide();
    if (refresh) refresh();
    else {
      auto* toggle = form.findChild<QPushButton*>("moreOptions");
      for (int n = 2; n < rows->rowCount(); ++n) {
        auto* item = rows->itemAt(n, QFormLayout::FieldRole);
        if (item && item->widget() == form.error) continue;
        rows->setRowVisible(n, op() != "clear" && (!toggle || n != rows->rowCount()-1 || toggle->isChecked()));
      }
      fit(form);
    }
  }
 public:
  EditAssets(MainWindow* w, DraftQueue* queue, size_t count)
      : form(w, "bulkEdit", {}, Inspector::tr("Review Changes…")), drafts(queue),
        preferred(w->settings().data.last_source_kind) {
    form.setWindowTitle(Inspector::tr("Edit %1 Assets").arg(count));
    field->setObjectName("editField");
    action->setObjectName("editAction");
    rows->addRow(Inspector::tr("&Field"), field);
    rows->addRow(Inspector::tr("&Action"), action);
    field->addItem(Inspector::tr("Tags"), "tags");
    field->addItem(Inspector::tr("Categories"), "categories");
    field->addItem(Inspector::tr("Authors"), "authors");
    field->addItem(Inspector::tr("License"), "license");
    field->addItem(Inspector::tr("Links"), "links");
    field->addItem(Inspector::tr("Sources"), "sources");
    field->addItem(Inspector::tr("Suggestions"), "suggestion");
    field->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    for (const auto& def : drafts->definitions) {
      auto id = def.value("id", "");
      const auto& scopes = def.at("scopes");
      if (field->findData(q(id)) >= 0 || std::find(scopes.begin(), scopes.end(), "asset") == scopes.end() ||
          def.value("type", "").starts_with("plugin:")) continue;
      definitions[id] = def;
      field->addItem(Inspector::tr("Custom · %1 (%2)").arg(q(def.value("name", "")), fieldTypeLabel(q(def.value("type", "")))), q(id));
    }
    QObject::connect(field, &QComboBox::currentIndexChanged, &form, [this] { choose(); });
    QObject::connect(action, &QComboBox::currentIndexChanged, &form, [this] { update(); });
    form.validate = [this] {
      request = {};
      request.group = "meta";
      request.action = op();
      if (!collect(request)) return;
      if (request.group == "meta" || request.group == "field")
        request.args["field"] = field->currentData().toString().toStdString();
      form.accept();
    };
    choose();
  }
  bool run(app::WindowBulk& bulk) {
    field->setFocus();
    rows->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    fit(form);
    if (!form.exec()) return false;
    bulk.action = request.group + "." + request.action;
    bulk.args = request.args;
    bulk.confirmed = request.action == "replace" || request.action == "clear";
    return true;
  }
};
}  // namespace

std::function<bool(app::WindowBulk&)> Inspector::bulkForm(size_t count) {
  return [dialog = std::make_shared<EditAssets>(window, window->drafts, count)](app::WindowBulk& request) {
    return dialog->run(request);
  };
}
