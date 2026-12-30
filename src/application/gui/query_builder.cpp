#include "search.hpp"
#include "am/services/catalog/query.hpp"
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace search {
namespace core = am::catalog::query;
QString display(const Json& j) { return QString::fromStdString(j.is_string() ? j.get<std::string>() : j.dump()); }
QString expression(const Json& q) {
  auto r = core::print({{"v", 3}, {"where", q.at("where")}, {"trash", q.value("trash", "exclude")}});
  if (!r || !r->at("expressible").get<bool>()) return {};
  return display(r->at("text"));
}

namespace {
using Item = QTreeWidgetItem;
QString kindOf(const Json& n) {
  if (n.contains("field")) return display(n.at("field"));
  return QString::fromStdString(n.begin().key());
}
using Choices = QList<QPair<QString, QString>>;
Choices fields() {
  return {{"word", Search::tr("Word")},
      {"phrase", Search::tr("Phrase")},
      {"tag", Search::tr("Tag")},
      {"category", Search::tr("Category")},
      {"format", Search::tr("Format")},
      {"source", Search::tr("Source")},
      {"collection", Search::tr("Collection")},
      {"name", Search::tr("File name")},
      {"health", Search::tr("Health")},
      {"review", Search::tr("Review")},
      {"attention", Search::tr("Marked for attention")},
      {"size", Search::tr("Size")},
      {"files", Search::tr("File count")},
      {"added", Search::tr("Date added")},
      {"modified", Search::tr("Date modified")},
      {"field", Search::tr("Custom field")}};
}
Choices operators() {
  return {{"eq", Search::tr("is")},
      {"lt", Search::tr("is less than")},
      {"le", Search::tr("is at most")},
      {"gt", Search::tr("is greater than")},
      {"ge", Search::tr("is at least")},
      {"between", Search::tr("is between")},
      {"exists", Search::tr("exists")}};
}
QString caption(const Choices& choices, const QString& code) {
  for (const auto& [key, name] : choices) if (key == code) return name;
  return code;
}
QString label(const Json& n) {
  if (n.contains("all")) return Search::tr("All of");
  if (n.contains("any")) return Search::tr("Any of");
  if (n.contains("not")) return Search::tr("None of");
  auto text = caption(fields(), kindOf(n));
  if (n.contains("id")) text += " " + display(n.at("id"));
  if (n.contains("op")) text += " " + caption(operators(), display(n.at("op")));
  if (n.contains("field") && !n.contains("value")) return text;
  const auto first = n.begin();
  const auto& v = n.contains("field") ? n.at("value") : first.value();
  if (!v.is_array()) return text + " " + display(v);
  QStringList parts;
  for (const auto& part : v) parts << display(part);
  return text + " " + parts.join(kindOf(n) == "category" ? " / " : Search::tr(" and "));
}
Item* append(Item* parent, const Json& n) {
  auto* item = new Item(parent, {label(n)});
  item->setData(0, Qt::UserRole, QString::fromStdString(n.dump()));
  if (n.contains("not")) append(item, n.at("not"));
  for (auto k : {"all", "any"})
    if (n.contains(k))
      for (auto& child : n.at(k)) append(item, child);
  item->setExpanded(true);
  return item;
}
Json node(Item* item) { return Json::parse(item->data(0, Qt::UserRole).toString().toStdString()); }
Json collect(Item* item) {
  auto n = node(item);
  if (n.contains("not")) {
    if (item->childCount() != 1) return Json::object();
    n["not"] = collect(item->child(0));
  }
  for (auto k : {"all", "any"})
    if (n.contains(k)) {
      n[k] = Json::array();
      for (int i = 0; i < item->childCount(); ++i) n[k].push_back(collect(item->child(i)));
    }
  return n;
}
bool group(Item* i) {
  auto n = node(i);
  return n.contains("all") || n.contains("any") || n.contains("not");
}
}  // namespace

std::optional<Json> build(QWidget* parent, const Json& initial, std::function<void(const QString&)> report) {
  QDialog dialog(parent);
  dialog.setObjectName("queryBuilder");
  dialog.resize(680, 540);
  dialog.setWindowTitle(Search::tr("Build query"));
  auto* layout = new QVBoxLayout(&dialog);
  auto* tree = new QTreeWidget;
  tree->setHeaderLabel(Search::tr("Conditions"));
  tree->setAccessibleName(Search::tr("Conditions"));
  layout->addWidget(tree);
  auto* root = tree->invisibleRootItem();
  auto* top = append(root, Json{{"all", Json::array()}});
  const auto& where = initial.at("where");
  if (where.contains("all")) {
    for (const auto& child : where.at("all")) append(top, child);
  } else if (!where.is_null()) {
    append(top, where);
  }
  auto* actions = new QHBoxLayout;
  layout->addLayout(actions);
  auto button = [&](QString text, auto handler) {
    auto* b = new QPushButton(text);
    b->setAutoDefault(false);
    actions->addWidget(b);
    QObject::connect(b, &QPushButton::clicked, &dialog, handler);
  };
  auto target = [&] {
    auto* i = tree->currentItem();
    return !i ? top : group(i) ? i : i->parent();
  };
  auto add = [&](Json n) {
    auto* p = target();
    p->setExpanded(true);
    tree->setCurrentItem(append(p, n));
  };
  button(Search::tr("+ All of"), [&] { add({{"all", Json::array()}}); });
  button(Search::tr("+ Any of"), [&] { add({{"any", Json::array()}}); });
  button(Search::tr("+ None of"), [&] {
    auto* item = target();
    item->setExpanded(true);
    auto* child = new Item(item, {Search::tr("None of")});
    child->setData(0, Qt::UserRole, QStringLiteral("{\"not\":null}"));
    tree->setCurrentItem(child);
  });
  button(Search::tr("Remove"), [&] {
    auto* i = tree->currentItem();
    if (i && i != top) delete i;
  });
  auto* form = new QFormLayout;
  layout->addLayout(form);
  auto* kind = new QComboBox;
  for (const auto& [code, title] : fields()) kind->addItem(title, code);
  kind->setObjectName("conditionField");
  auto* op = new QComboBox;
  op->setObjectName("conditionOperator");
  auto* id = new QLineEdit;
  auto* value = new QLineEdit;
  value->setObjectName("conditionValue");
  auto* high = new QLineEdit;
  auto* condition = new QHBoxLayout;
  condition->addWidget(kind);
  condition->addWidget(op);
  condition->addWidget(id);
  form->addRow(Search::tr("Field"), condition);
  auto* range = new QHBoxLayout;
  range->addWidget(value);
  range->addWidget(high);
  form->addRow(Search::tr("Value"), range);
  id->setPlaceholderText(Search::tr("Field ID"));
  high->setPlaceholderText(Search::tr("Upper bound"));
  kind->setAccessibleName(Search::tr("Field"));
  op->setAccessibleName(Search::tr("Operator"));
  value->setAccessibleName(Search::tr("Value"));
  id->setAccessibleName(id->placeholderText());
  high->setAccessibleName(high->placeholderText());
  auto update = [&] {
    auto k = kind->currentData().toString();
    op->clear();
    const bool rangeField = QStringList{"size", "files", "added", "modified"}.contains(k);
    for (const auto& [code, title] : operators())
      if (code == "eq" || (code == "exists" ? k == "field" : rangeField)) op->addItem(title, code);
    id->setVisible(k == "field");
    if (k == "review") value->setText("pending");
    else if (k == "attention") value->setText("marked");
    else if (value->isReadOnly()) value->clear();
    value->setReadOnly(k == "review" || k == "attention");
    value->setPlaceholderText(k == "category"     ? Search::tr("Path as a JSON array of segments")
                              : k == "collection" ? Search::tr("Collection ID")
                                                  : QString());
  };
  QObject::connect(op, &QComboBox::currentIndexChanged, &dialog, [&] {
    const auto name = op->currentData().toString();
    high->setVisible(name == "between");
    value->setEnabled(name != "exists");
  });
  QObject::connect(kind, &QComboBox::currentIndexChanged, &dialog, update);
  update();
  auto* buttons = new QHBoxLayout;
  layout->addLayout(buttons);
  auto* addLeaf = new QPushButton(Search::tr("Add condition"));
  auto* replace = new QPushButton(Search::tr("Replace selected"));
  buttons->addWidget(addLeaf);
  buttons->addWidget(replace);
  auto* warning = new QLabel;
  warning->setTextFormat(Qt::PlainText);
  layout->addWidget(warning);
  const auto warn = [&](const QString& text) {
    warning->setText(text);
    if (report) report(text);
  };
  QObject::connect(tree, &QTreeWidget::currentItemChanged, &dialog, [&](Item* item) {
    replace->setEnabled(item && !group(item));
    if (!item || group(item)) return;
    auto n = node(item);
    kind->setCurrentIndex(kind->findData(kindOf(n)));
    op->setCurrentIndex(op->findData(display(n.value("op", "eq"))));
    id->setText(display(n.value("id", "")));
    auto v = n.contains("field") ? n.value("value", Json("")) : n.begin().value();
    if (op->currentData().toString() == "between") {
      value->setText(display(v[0]));
      high->setText(display(v[1]));
    } else
      value->setText(display(v));
  });
  tree->setCurrentItem(top);
  auto change = [&](bool replacing) {
    const auto k = kind->currentData().toString().toStdString(), name = op->currentData().toString().toStdString();
    auto v = value->text().toStdString();
    Json n = {{"field", k}, {"op", name}};
    if (k == "word" || k == "phrase")
      n = {{k, v}};
    else {
      if (k == "field") n["id"] = id->text().toStdString();
      if (name == "between")
        n["value"] = {v, high->text().toStdString()};
      else if (k == "category") {
        auto paths = Json::parse(v, nullptr, false);
        if (!paths.is_array()) {
          warn(Search::tr("Enter a JSON array, e.g. [\"Models\", \"Cars\"]."));
          return;
        }
        n["value"] = paths;
      } else if (name != "exists")
        n["value"] = v;
    }
    if (!core::normalize({{"v", 3}, {"where", n}})) {
      warn(Search::tr("Check the field, operator and value."));
      return;
    }
    warning->clear();
    if (!replacing)
      add(n);
    else if (auto* i = tree->currentItem(); i && !group(i)) {
      i->setText(0, label(n));
      i->setData(0, Qt::UserRole, QString::fromStdString(n.dump()));
    }
  };
  QObject::connect(addLeaf, &QPushButton::clicked, &dialog, [&] { change(false); });
  QObject::connect(replace, &QPushButton::clicked, &dialog, [&] { change(true); });
  auto* box = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
  layout->addWidget(box);
  Json result = initial;
  result["v"] = 3;
  auto validate = [&] {
    result["where"] = top->childCount() == 1 ? collect(top->child(0)) : collect(top);
    return core::normalize(result);
  };
  QObject::connect(box, &QDialogButtonBox::accepted, &dialog, [&] {
    if (validate())
      dialog.accept();
    else
      warn(Search::tr("Check groups. Any of needs a condition and None of needs exactly one."));
  });
  QObject::connect(box, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
  if (dialog.exec() != QDialog::Accepted) return {};
  auto normalized = validate();
  if (!normalized) return {};
  return *normalized;
}
}  // namespace search
