#pragma once
#include "window_rules.hpp"
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPointer>
#include <QScreen>
#include <QTreeWidget>
#include <map>
#include <string>
#include <QVBoxLayout>
#include <vector>

namespace am::catalog::query { struct EditorValues; }

namespace rules {
std::function<void()> tagField(QVBoxLayout*, const am::catalog::query::EditorValues&,
                               std::vector<std::string>&, std::function<void()> changed);

class Form final : public QDialog {
 public:
  QFormLayout* rows = new QFormLayout;
  QLabel* error = new QLabel;
  QPushButton* submit;
  std::function<void()> validate;
  Form(QWidget* parent, const QString& id, const QString& title, const QString& verb) : QDialog(parent) {
    setObjectName(id);
    setWindowTitle(title);
    auto* layout = new QVBoxLayout(this);
    rules::applySpacing(layout);
    layout->addStrut(qMin(rules::questionWidth, screen()->availableGeometry().width() - 4) - 2 * rules::margin);
    rows->setRowWrapPolicy(QFormLayout::WrapLongRows);
    rows->setSpacing(rules::gap);
    layout->addLayout(rows);
    error->setWordWrap(true);
    error->setTextFormat(Qt::PlainText);
    error->setTextInteractionFlags(Qt::TextSelectableByMouse);
    error->setObjectName("formError");
    error->hide();
    layout->addWidget(error);
    auto* choices = new QDialogButtonBox(QDialogButtonBox::Cancel);
    submit = choices->addButton(verb, QDialogButtonBox::AcceptRole);
    submit->setObjectName("formSubmit");
    layout->addWidget(choices);
    submit->setDefault(true);
    connect(choices, &QDialogButtonBox::accepted, this, [this] { if (validate) validate(); });
    connect(choices, &QDialogButtonBox::rejected, this, &QDialog::reject);
  }
  QLineEdit* input(QString id, QString label, QString value = {}) {
    auto* field = new QLineEdit(value);
    field->setObjectName(id);
    rows->addRow(label, field);
    return field;
  }
  void fail(const QString& reason, QWidget* field = nullptr) {
    if (field) {
      int row, anchor;
      QFormLayout::ItemRole role;
      QWidget* target = field;
      while (rows->indexOf(target) < 0 && target->parentWidget() && target->parentWidget() != this)
        target = target->parentWidget();
      rows->getWidgetPosition(target, &row, &role);
      if (row >= 0) {
        if (rows->indexOf(error) >= 0) {
          const auto old = rows->takeRow(error);
          delete old.fieldItem;
        } else layout()->removeWidget(error);
        rows->getWidgetPosition(target, &anchor, &role);
        rows->insertRow(anchor + 1, error);
      }
      field->setFocus();
    }
    error->setText(reason);
    error->show();
    rules::sizeToContents(*this);
  }
  std::function<void(QString)> saving() {
    setEnabled(false);
    return [form = QPointer<Form>(this)](QString reason) {
      if (!form) return;
      form->setEnabled(true);
      if (reason.isEmpty()) form->accept();
      else form->fail(reason);
    };
  }
  void reject() override { if (isEnabled()) QDialog::reject(); }
  int run() {
    // The button box is constructed before the form fields. Start in the first
    // editable row and keep Cancel as the default for destructive questions.
    auto* cancel = findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Cancel);
    if (cancel->isDefault()) { submit->setAutoDefault(false); cancel->setFocus(); }
    else {
      submit->setDefault(true);
      auto* first = findChild<QLineEdit*>();
      if (first && !first->isReadOnly()) first->setFocus();
      else if (auto* picker = findChild<QTreeWidget*>()) picker->setFocus();
      else submit->setFocus();
    }
    rows->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    rules::sizeToContents(*this);
    return exec();
  }
};

using Path = std::vector<std::string>;
// Paths are parent-first, with the empty root at index zero.
inline int pickCategory(Form& form, QString id, QString caption, const std::vector<Path>& paths,
                        const QStringList& labels, const Path& parent, QString title, QString verb) {
  Form picker(&form, id, title, verb);
  auto* view = new QTreeWidget;
  view->setAccessibleName(caption);
  view->setHeaderHidden(true);
  view->setMinimumHeight(view->fontMetrics().height() * 5);
  rules::styleView(view);
  picker.rows->addRow(view);
  std::map<Path, QTreeWidgetItem*> nodes;
  for (size_t i = 0; i < paths.size(); ++i) {
    auto prefix = paths[i];
    if (i) prefix.pop_back();
    auto* item = new QTreeWidgetItem(i ? nodes.at(prefix) : view->invisibleRootItem(),
                                     {i ? QString::fromStdString(paths[i].back()) : labels.front()});
    item->setData(0, Qt::UserRole, int(i));
    nodes.emplace(paths[i], item);
    if (paths[i] == parent) view->setCurrentItem(item);
  }
  view->expandAll();
  picker.validate = [&] { if (view->currentItem()) picker.accept(); };
  QObject::connect(view, &QTreeWidget::itemDoubleClicked, &picker, &QDialog::accept);
  if (!picker.run()) return -1;
  return view->currentItem()->data(0, Qt::UserRole).toInt();
}
}  // namespace rules
