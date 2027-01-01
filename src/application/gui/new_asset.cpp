#include "window_rules.hpp"
#include "file_actions.hpp"
#include "window.hpp"
#include "asset_model.hpp"
#include <QFormLayout>
#include <QShortcut>
#include <QToolButton>
#include <QDialogButtonBox>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QScreen>
#include <QTreeWidget>
#include <QFileInfo>
#include <QDir>
#include <QApplication>

NewAsset::NewAsset(FileActions* controller) : QDialog(controller->window), actions(controller) {
  setObjectName("newAsset");
  setWindowTitle(tr("New Asset"));
  setAttribute(Qt::WA_DeleteOnClose);
  auto* layout = new QVBoxLayout(this);
  rules::applySpacing(layout);
  form = new QWidget;
  layout->addWidget(form);
  auto* grid = new QFormLayout(form);
  grid->setContentsMargins(0, 0, 0, 0);
  grid->setFormAlignment(Qt::AlignTop);
  grid->setSpacing(rules::gap);
  grid->setLabelAlignment(Qt::AlignRight | Qt::AlignTop);
  grid->setRowWrapPolicy(QFormLayout::WrapLongRows);
  grid->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
  title = new QLineEdit;
  title->setObjectName("assetTitle");
  title->setAccessibleName(tr("Title"));
  auto* titleColumn = new QVBoxLayout;
  auto* titleLabel = new QLabel(tr("&Title"));
  titleLabel->setBuddy(title);
  grid->addRow(titleLabel, titleColumn);
  titleColumn->addWidget(title);
  auto* titleError = new QLabel(tr("Enter a title."));
  titleError->setObjectName("titleProblem");
  titleError->hide();
  titleColumn->addWidget(titleError);
  connect(title, &QLineEdit::textChanged, titleError, &QLabel::hide);
  auto field = [grid](QString label) {
    auto* column = new QVBoxLayout;
    column->setSpacing(5);
    grid->addRow(label, column);
    return column;
  };
  auto* column = field(tr("Files"));
  list = new QTreeWidget;
  list->setObjectName("newFiles");
  list->setAccessibleName(tr("Files"));
  list->setHeaderLabels({tr("Name"), tr("Size"), QString{}});
  list->setRootIsDecorated(false);
  list->setSelectionMode(QAbstractItemView::ExtendedSelection);
  list->header()->setStretchLastSection(false);
  list->header()->setSectionResizeMode(0, QHeaderView::Stretch);
  list->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
  list->header()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
  const auto fitFiles = [this] {
    // Keep room for the remaining fields. Hypothesis: up to half a screen of rows.
    const int row = qMax(list->fontMetrics().height(), list->sizeHintForRow(0));
    const int rows = qMax(3, list->topLevelItemCount());
    const int height = qMin(rows * row, screen()->availableGeometry().height() / 2);
    list->setMinimumHeight(height + list->header()->sizeHint().height() + 2 * list->frameWidth());
  };
  connect(list->model(), &QAbstractItemModel::rowsInserted, this, fitFiles);
  connect(list->model(), &QAbstractItemModel::rowsRemoved, this, fitFiles);
  fitFiles();
  list->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Ignored);
  auto* hint = rules::emptyHint(list->viewport(), tr("Drop files here or choose Add Files…"));
  auto update = [this, hint] { hint->setVisible(!list->topLevelItemCount()); };
  connect(list->model(), &QAbstractItemModel::rowsInserted, this, update);
  connect(list->model(), &QAbstractItemModel::rowsRemoved, this, update);
  update();
  column->addWidget(list);
  auto* buttons = new QHBoxLayout;
  auto* add = new QPushButton(tr("Add Files…"));
  add->setObjectName("pickFiles");
  buttons->addWidget(add);
  buttons->addStretch();
  column->addLayout(buttons);
  connect(add, &QPushButton::clicked, this, [this] { append(actions->pick(false)); });
  actions->watch(list, nullptr, [this](QStringList files) { append(files); });
  auto* remove = new QShortcut(QKeySequence::Delete, list);
  remove->setContext(Qt::WidgetWithChildrenShortcut);
  connect(remove, &QShortcut::activated, this, [this] {
    problem->hide();
    for (auto* item : list->selectedItems()) {
      paths.removeAt(list->indexOfTopLevelItem(item));
      delete item;
    }
  });
  problem = new QLabel;
  problem->setObjectName("assetProblem");
  problem->setTextFormat(Qt::PlainText);
  problem->setWordWrap(true);
  problem->hide();
  auto* check = new QHBoxLayout;
  check->addWidget(problem, 1);
  stop = new QPushButton(tr("Cancel"));
  stop->setObjectName("stopCheckingFiles");
  stop->hide();
  check->addWidget(stop);
  connect(stop, &QPushButton::clicked, this, &NewAsset::reject);
  column->addLayout(check);
  classification(field(tr("Tags")), false);
  classification(field(tr("Categories")), true);
  auto* end = new QDialogButtonBox(QDialogButtonBox::Cancel);
  cancel = end->button(QDialogButtonBox::Cancel);
  create = end->addButton(tr("Create"), QDialogButtonBox::AcceptRole);
  create->setObjectName("createAsset");
  layout->addWidget(end);
  for (auto* button : findChildren<QPushButton*>()) button->setAutoDefault(false);
  create->setDefault(true);
  connect(cancel, &QPushButton::clicked, this, &NewAsset::reject);
  connect(create, &QPushButton::clicked, this, [this, titleError] {
    finishTags();
    if (title->text().trimmed().isEmpty()) {
      titleError->show();
      title->setFocus();
    } else actions->create(this);
  });
  rules::sizeToContents(*this);
  title->setFocus();
}

void NewAsset::append(QStringList files) {
  for (auto& path : files) {
    auto* item = new QTreeWidgetItem(QStringList{QFileInfo(path).fileName(), tr("Checking…")});
    list->addTopLevelItem(item);
    item->setToolTip(0, QDir::toNativeSeparators(path).toHtmlEscaped());
    auto* remove = new QToolButton;
    remove->setAutoRaise(true);
    remove->setObjectName("removeAssetFile");
    remove->setText("×");
    remove->setAccessibleName(tr("Remove %1").arg(item->text(0)));
    list->setItemWidget(item, 2, remove);
    connect(remove, &QToolButton::clicked, this, [this, item] {
      problem->hide();
      paths.removeAt(list->indexOfTopLevelItem(item));
      delete item;
      list->setFocus();
    });
    paths << path;
    const auto index = QPersistentModelIndex(list->indexFromItem(item));
    actions->workers.start([guard = QPointer<NewAsset>(this), path, index] {
      const QFileInfo info(path);
      const bool regular = info.isFile() && !info.isSymLink();
      const auto bytes = info.size();
      QMetaObject::invokeMethod(qApp, [guard, index, regular, bytes] {
        if (guard && index.isValid())
          guard->list->itemFromIndex(index)->setText(1, regular ? dataSizeText(double(bytes)) : tr("Unavailable"));
      });
    });
  }
}

void NewAsset::checking(bool active, const QString& error) {
  for (auto* widget : form->findChildren<QWidget*>(QString(), Qt::FindDirectChildrenOnly))
    if (widget != stop && widget != problem) widget->setEnabled(!active);
  create->setEnabled(!active);
  cancel->setEnabled(!active);
  stop->setVisible(active);
  if (active) stop->setFocus();
  problem->setText(active ? tr("Checking files…") : error);
  problem->setVisible(!problem->text().isEmpty());
  if (!error.isEmpty()) list->setFocus();
}

void NewAsset::reject() {
  if (!create->isEnabled()) {
    actions->cancel(true);
    return;
  }
  if (!title->text().isEmpty() || !paths.isEmpty() || !tags.empty() || !categories.empty() ||
      !form->findChild<QLineEdit*>("tagInput")->text().isEmpty() ||
      !form->findChild<QLineEdit*>("categorySearch")->text().isEmpty()) {
    const auto name = title->text().trimmed();
    if (!rules::ask(this, "discardAsset", tr("Discard New Asset"),
        name.isEmpty() ? tr("Discard this new asset?") : tr("Discard new asset “%1”?").arg(name),
        tr("The form will be cleared. Your source files will stay on disk."), tr("Discard"), tr("Keep Editing"))) return;
  }
  QDialog::reject();
}
