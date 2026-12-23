#include "inspector.hpp"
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

void Inspector::editDialog() { editForm(nullptr); }
bool Inspector::editBulk(app::WindowBulk& request) { return editForm(&request); }

bool Inspector::editForm(app::WindowBulk* bulk) {
  if (bulk ? !window->drafts->editable() : !canEdit()) return false;
  // Selection and the index can change while a modal dialog processes events.
  const auto source = data;
  const auto doc = bulk ? Json::object() : window->drafts->overlay(source);
  const auto metadata = bulk ? Json::object() : doc.at("asset").value("metadata", Json::object());
  QDialog dialog(window);
  dialog.setObjectName(bulk ? "bulkEdit" : "editDialog");
  dialog.setWindowTitle(bulk ? tr("Edit %1 Assets…").arg(bulk->ids.size()) : tr("Edit details"));
  auto* form = new QFormLayout(&dialog);
  auto* field = new QComboBox;
  field->setObjectName("editField");
  form->addRow(tr("&Field"), field);
  if (!bulk) {
    field->addItem(tr("Title"), "title");
    field->addItem(tr("Description"), "description");
  }
  field->addItem(tr("Tags"), "tags");
  field->addItem(tr("Categories"), "categories");
  field->addItem(tr("Authors"), "authors");
  field->addItem(tr("License"), "license");
  if (bulk) {
    field->addItem(tr("Links"), "links");
    field->addItem(tr("Suggestions"), "suggestion");
  } else {
    field->addItem(tr("Links"), "links");
    field->addItem(tr("Dates"), "dates");
  }
  const int standard = field->count();
  auto addFields = [&](const Json& definitions) {
    for (const auto& def : definitions) {
      const auto id = QString::fromStdString(def.at("id").get<std::string>());
      const auto& scopes = def.at("scopes");
      if (field->findData(id) >= 0 || std::find(scopes.begin(), scopes.end(), "asset") == scopes.end() ||
          def.value("type", "").starts_with("plugin:")) continue;
      field->addItem(tr("Custom · %1 (%2)").arg(QString::fromStdString(def.value("name", "")),
                                                QString::fromStdString(def.value("type", ""))), id);
    }
  };
  if (doc.contains("field_definitions")) addFields(doc.at("field_definitions"));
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
  form->addRow(tr("&Value"), value);
  form->addRow(tr("Value or &JSON"), text);
  form->addRow(tr("&With"), replacement);
  form->addRow(tr("&Unit"), unit);
  auto* hint = new QLabel;
  hint->setTextFormat(Qt::PlainText);
  hint->setWordWrap(true);
  form->addRow(hint);
  auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
  buttons->button(QDialogButtonBox::Ok)->setText(bulk ? tr("Review changes…") : tr("Apply to draft"));
  form->addRow(buttons);
  auto refresh = [&] {
    const auto key = field->currentData().toString().toStdString();
    const auto op = action->currentData().toString();
    const bool custom = field->currentIndex() >= standard;
    const bool clear = op == "clear" || key == "suggestion";
    const bool single = key == "title" || (key == "tags" && op != "replace");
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
    Json previous;
    if (metadata.contains(key)) previous = metadata.at(key);
    if (custom && metadata.contains("custom_values"))
      for (const auto& item : metadata.at("custom_values"))
        if (item.at("field_id") == key) {
          previous = item.at("value");
          unit->setText(QString::fromStdString(item.value("unit", "")));
        }
    if (key == "tags" && single) {
      hint->setText(tr("Enter one tag. Matching ignores case and extra spaces."));
    } else if (key == "title" || key == "description") {
      if (previous.is_string()) {
        auto v = QString::fromStdString(previous.get<std::string>());
        if (single) value->setText(v);
        else text->setPlainText(v);
      }
    } else {
      if (bulk && (key == "authors" || key == "links")) {
        hint->setText(key == "links" ? tr("Enter one link as JSON with url and rel.") :
                                      tr("Enter one author as JSON with name."));
        return;
      }
      if (key == "categories") {
        if (op != "replace") {
          hint->setText(tr("Enter one path as a JSON array, for example [\"Furniture\", \"Seats\"]."));
          return;
        }
        for (auto& item : previous) item = Json(item.at("path"));
        hint->setText(tr("Enter a JSON array of category paths."));
      } else if (key == "tags") hint->setText(tr("Enter a JSON array of tags."));
      else hint->setText(tr("Enter a JSON value. Quote strings, integers and decimals."));
      if (!previous.is_null()) text->setPlainText(QString::fromStdString(previous.dump(2)));
    }
  };
  auto choose = [&] {
    QSignalBlocker block(action);
    action->clear();
    const auto key = field->currentData().toString();
    if (key == "suggestion") {
      action->addItem(tr("Confirm all"), "confirm");
      action->addItem(tr("Dismiss all"), "dismiss");
      action->addItem(tr("Record all rejections"), "reject");
    } else if (bulk && (key == "authors" || key == "links")) {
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
    if (key != "suggestion" && request.action != "clear") {
      if (value->isVisible()) request.args["value"] = value->text().toStdString();
      else if (key == "description") request.args["value"] = text->toPlainText().toStdString();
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
    if (bulk) {
      if (key == "authors" || key == "links") {
        request.args[request.action] = am::metadata::Json(request.args.at("value"));
        request.args.erase("value");
        request.action = "set";
      }
      bulk->action = request.group + "." + request.action;
      bulk->args = request.args;
      if (request.action == "replace" || request.action == "clear") {
        auto what = field->currentText();
        if (request.action == "replace") {
          what += " · " + QString::fromStdString(request.args.at("value").dump());
          if (request.args.contains("to")) what += " → " + QString::fromStdString(request.args.at("to").dump());
        }
        QMessageBox decision(QMessageBox::Warning, dialog.windowTitle(),
                             tr("%1 · %2\nApply to %3 selected assets?")
                                 .arg(action->currentText(), what, QString::number(bulk->ids.size())), QMessageBox::Ok | QMessageBox::Cancel, &dialog);
        decision.setObjectName("bulkEdit");
        decision.setTextFormat(Qt::PlainText);
        decision.setDefaultButton(QMessageBox::Cancel);
        if (decision.exec() != QMessageBox::Ok) return;
        bulk->confirmed = true;
      }
      dialog.accept();
      return;
    }
    auto error = window->drafts->add(source, std::move(request));
    if (!error.isEmpty()) {
      window->recordMessage(error, am::log::Level::warning);
      hint->setText(error);
    }
    else dialog.accept();
  });
  choose();
  dialog.resize(450, dialog.sizeHint().height());
  return dialog.exec() == QDialog::Accepted;
}
