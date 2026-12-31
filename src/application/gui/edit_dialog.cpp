#include "window_rules.hpp"
#include "inspector.hpp"
#include "source_input.hpp"
#include "tag_manager.hpp"
#include "draft_queue.hpp"
#include "window.hpp"
#include "am/foundation/json_text.hpp"

#include "am/application/window_bulk.hpp"
#include <QMessageBox>
#include <QComboBox>
#include <QCompleter>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>

bool Inspector::editBulk(app::WindowBulk& bulk) {
  if (!window->drafts->editable()) return false;
  QDialog dialog(window);
  dialog.setObjectName("bulkEdit");
  dialog.setWindowTitle(tr("Edit %1 Assets…").arg(bulk.ids.size()));
  auto* form = new QFormLayout(&dialog);
  auto* field = new QComboBox;
  field->setObjectName("editField");
  form->addRow(tr("&Field"), field);
  field->addItem(tr("Tags"), "tags");
  field->addItem(tr("Categories"), "categories");
  field->addItem(tr("Authors"), "authors");
  field->addItem(tr("License"), "license");
  field->addItem(tr("Links"), "links");
  field->addItem(tr("Sources"), "sources");
  field->addItem(tr("Suggestions"), "suggestion");
  const int standard = field->count();
  auto addFields = [&](const Json& definitions) {
    for (const auto& def : definitions) {
      const auto id = QString::fromStdString(def.at("id").get<std::string>());
      const auto& scopes = def.at("scopes");
      if (field->findData(id) >= 0 || std::find(scopes.begin(), scopes.end(), "asset") == scopes.end() ||
          def.value("type", "").starts_with("plugin:")) continue;
      field->addItem(tr("Custom · %1 (%2)").arg(QString::fromStdString(def.value("name", "")),
                                                fieldTypeLabel(QString::fromStdString(def.value("type", "")))), id);
    }
  };
  addFields(window->drafts->definitions);
  auto* action = new QComboBox;
  action->setObjectName("editAction");
  form->addRow(tr("&Action"), action);
  auto* value = new QLineEdit;
  value->setObjectName("editValue");
  auto* complete = new QCompleter(window->drafts->tags, &dialog);
  complete->setCaseSensitivity(Qt::CaseInsensitive);
  auto* text = new QPlainTextEdit;
  text->setObjectName("editText");
  text->setTabChangesFocus(true);
  auto* replacement = new QLineEdit;
  replacement->setObjectName("replacement");
  auto* unit = new QLineEdit;
  unit->setObjectName("editUnit");
  auto* source = new SourceInput(window->drafts, window->config.data.last_source_kind);
  source->setObjectName("bulkSource");
  form->addRow(source);
  form->addRow(tr("&Value"), value);
  form->addRow(tr("Value or &JSON"), text);
  form->addRow(tr("&With"), replacement);
  form->addRow(tr("&Unit"), unit);
  auto* hint = new QLabel;
  hint->setTextFormat(Qt::PlainText);
  hint->setWordWrap(true);
  form->addRow(hint);
  auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
  buttons->button(QDialogButtonBox::Ok)->setText(tr("Review changes…"));
  form->addRow(buttons);
  auto refresh = [&] {
    const auto key = field->currentData().toString().toStdString();
    const auto op = action->currentData().toString();
    const bool custom = field->currentIndex() >= standard;
    form->setRowVisible(source, key == "sources");
    const bool clear = op == "clear" || key == "suggestion" || key == "sources";
    const bool single = key == "tags" && op != "replace";
    form->setRowVisible(value, single && !clear);
    form->setRowVisible(text, !single && !clear);
    form->setRowVisible(unit, custom && !clear);
    form->setRowVisible(replacement, op == "replace_item");
    for (QWidget* input : {static_cast<QWidget*>(value), static_cast<QWidget*>(text)})
      qobject_cast<QLabel*>(form->labelForField(input))->setText(op == "replace_item" ? tr("&Replace") : tr("&Value"));
    replacement->clear();
    value->setCompleter(key == "tags" ? complete : nullptr);
    value->clear();
    text->clear();
    unit->clear();
    hint->clear();
    if (clear) return;
    if (key == "tags" && single) {
      hint->setText(tr("Enter one tag. Matching ignores case and extra spaces."));
    } else {
      if (key == "authors" || key == "links") {
        hint->setText(key == "links" ? tr("Enter one link as JSON with url and rel.") :
                                      tr("Enter one author as JSON with name."));
        return;
      }
      if (key == "categories") {
        if (op != "replace") {
          hint->setText(tr("Enter one path as a JSON array, for example [\"Furniture\", \"Seats\"]."));
          return;
        }
        hint->setText(tr("Enter a JSON array of category paths."));
      } else if (key == "tags") hint->setText(tr("Enter a JSON array of tags."));
      else hint->setText(tr("Enter a JSON value. Quote strings, integers and decimals."));
    }
  };
  auto choose = [&] {
    QSignalBlocker block(action);
    action->clear();
    const auto key = field->currentData().toString();
    if (key == "sources") {
      action->addItem(tr("Add source"), "add");
      action->addItem(tr("Remove source"), "remove");
      action->addItem(tr("Confirm source"), "confirm");
    } else if (key == "suggestion") {
      action->addItem(tr("Confirm all"), "confirm");
      action->addItem(tr("Dismiss all"), "dismiss");
      action->addItem(tr("Record all rejections"), "reject");
    } else if (key == "authors" || key == "links") {
      action->addItem(tr("Add"), "add");
      action->addItem(tr("Remove"), "remove");
    } else if (key == "tags" || key == "categories") {
      action->addItem(tr("Add"), "add");
      action->addItem(tr("Remove"), "remove");
      action->addItem(tr("Replace item"), "replace_item");
      action->addItem(tr("Replace list"), "replace");
    } else {
      action->addItem(tr("Set"), "set");
      action->addItem(tr("Clear"), "clear");
    }
    refresh();
  };
  connect(field, &QComboBox::currentIndexChanged, &dialog, choose);
  connect(action, &QComboBox::currentIndexChanged, &dialog, refresh);
  connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
  connect(buttons, &QDialogButtonBox::accepted, &dialog, [&] {
    const auto key = field->currentData().toString().toStdString();
    am::metadata::Request request;
    request.group = key == "tags" ? "tag" : key == "categories" ? "category" :
                    field->currentIndex() >= standard ? "field" : "meta";
    request.action = action->currentData().toString().toStdString();
    if (key == "suggestion") request.group = "suggestion";
    if (request.group == "field" || request.group == "meta") request.args["field"] = key;
    if (key == "sources") {
      auto problem = source->validate();
      if (!problem.isEmpty()) { hint->setText(problem); return; }
      request.args[request.action] = source->value();
      request.action = "set";
    } else if (key != "suggestion" && request.action != "clear") {
      if (value->isVisible()) request.args["value"] = value->text().toStdString();
      else {
        auto raw = text->toPlainText().toStdString();
        if (!am::json::parse_strict(raw)) {
          hint->setText(tr("Enter valid JSON with unique keys."));
          window->recordMessage(hint->text(), am::log::Level::warning);
          return;
        }
        request.args["value"] = am::metadata::Json::parse(raw, nullptr, false);
      }
      if (request.action == "replace_item") {
        request.action = "replace";
        const auto next = replacement->text().toStdString();
        if (key == "tags") request.args["to"] = next;
        else {
          if (!am::json::parse_strict(next)) {
            hint->setText(tr("Enter a replacement path as a JSON array."));
            window->recordMessage(hint->text(), am::log::Level::warning);
            return;
          }
          request.args["to"] = am::metadata::Json::parse(next, nullptr, false);
        }
      }
      if (unit->isVisible() && !unit->text().isEmpty()) request.args["unit"] = unit->text().toStdString();
    }
    if (key == "authors" || key == "links") {
      request.args[request.action] = am::metadata::Json(request.args.at("value"));
      request.args.erase("value");
      request.action = "set";
    }
    bulk.action = request.group + "." + request.action;
    bulk.args = request.args;
    if (request.action == "replace" || request.action == "clear") {
      const bool replacing = request.action == "replace";
      const int count = int(bulk.ids.size());
      auto formatValue = [](const auto& v) {
        return QString::fromStdString(v.is_string() ? v.template get<std::string>() : v.dump());
      };
      auto note = action->currentText();
      if (replacing) {
        note += " · " + formatValue(request.args.at("value"));
        if (request.args.contains("to")) note += " → " + formatValue(request.args.at("to"));
      }
      rules::Question decision(&dialog, "bulkEdit", tr("Edit %Ln Assets", nullptr, count),
          (replacing ? tr("Replace “%1” on %Ln selected assets?", nullptr, count)
                     : tr("Clear “%1” on %Ln selected assets?", nullptr, count)).arg(field->currentText()),
          {note, tr("You can review the changes before writing them.")}, replacing ? tr("Replace…") : tr("Clear…"));
      if (!decision.exec()) return;
      bulk.confirmed = true;
    }
    dialog.accept();
  });
  choose();
  dialog.resize(450, dialog.sizeHint().height());
  return dialog.exec() == QDialog::Accepted;
}
