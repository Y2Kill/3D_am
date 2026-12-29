#include "file_actions.hpp"
#include "window.hpp"
#include "asset_model.hpp"
#include <QFormLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QScrollArea>
#include <QTreeWidget>
#include <QFileInfo>
#include <QApplication>

NewAsset::NewAsset(FileActions* controller) : QDialog(controller->window), actions(controller) {
  setObjectName("newAsset");
  setWindowTitle(tr("New Asset"));
  setAttribute(Qt::WA_DeleteOnClose);
  auto* layout = new QVBoxLayout(this);
  layout->setContentsMargins(12, 12, 12, 12);
  auto* scroll = new QScrollArea;
  scroll->setAccessibleName(windowTitle());
  scroll->setWidgetResizable(true);
  scroll->setFrameShape(QFrame::NoFrame);
  layout->addWidget(scroll);
  form = new QWidget;
  scroll->setWidget(form);
  auto* grid = new QFormLayout(form);
  grid->setContentsMargins(0, 0, 0, 0);
  grid->setFormAlignment(Qt::AlignTop);
  grid->setHorizontalSpacing(12);
  grid->setVerticalSpacing(10);
  grid->setLabelAlignment(Qt::AlignRight | Qt::AlignTop);
  grid->setRowWrapPolicy(QFormLayout::WrapLongRows);
  grid->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
  title = new QLineEdit;
  title->setObjectName("assetTitle");
  title->setAccessibleName(tr("Title"));
  grid->addRow(tr("Title"), title);
  auto field = [grid](QString label) {
    auto* column = new QVBoxLayout;
    column->setSpacing(5);
    grid->addRow(label, column);
    return column;
  };
  classification(field(tr("Tags")), false);
  classification(field(tr("Categories")), true);
  auto* column = field(tr("Files"));
  list = new QTreeWidget;
  list->setObjectName("newFiles");
  list->setAccessibleName(tr("Files"));
  list->setHeaderLabels({tr("Name"), tr("Size")});
  list->setRootIsDecorated(false);
  list->setSelectionMode(QAbstractItemView::ExtendedSelection);
  list->header()->setStretchLastSection(false);
  list->header()->setSectionResizeMode(0, QHeaderView::Stretch);
  list->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
  list->setMinimumHeight(4 * list->fontMetrics().height() + list->header()->sizeHint().height());
  list->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Ignored);
  auto* hint = new QTreeWidgetItem(list, {tr("Drop files here")});
  hint->setFlags(Qt::ItemIsEnabled);
  column->addWidget(list);
  auto* buttons = new QHBoxLayout;
  auto* add = new QPushButton(tr("Add Files…"));
  auto* remove = new QPushButton(tr("Remove"));
  add->setObjectName("pickFiles");
  remove->setObjectName("removeInput");
  remove->setEnabled(false);
  buttons->addWidget(add);
  buttons->addWidget(remove);
  buttons->addStretch();
  column->addLayout(buttons);
  connect(add, &QPushButton::clicked, this, [this] { append(actions->pick(false)); });
  actions->watch(list, nullptr, [this](QStringList files) { append(files); });
  connect(list, &QTreeWidget::itemSelectionChanged, this, [this, remove] {
    remove->setEnabled(!list->selectedItems().isEmpty());
  });
  connect(remove, &QPushButton::clicked, this, [this] {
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
  layout->addLayout(check);
  auto* end = new QHBoxLayout;
  end->addStretch();
  cancel = new QPushButton(tr("Cancel"));
  create = new QPushButton(tr("Create"));
  create->setObjectName("createAsset");
  end->addWidget(cancel);
  end->addWidget(create);
  layout->addLayout(end);
  for (auto* button : findChildren<QPushButton*>()) button->setAutoDefault(false);
  create->setDefault(true);
  connect(cancel, &QPushButton::clicked, this, &NewAsset::reject);
  connect(create, &QPushButton::clicked, this, [this] {
    finishTags();
    if (title->text().trimmed().isEmpty()) {
      checking(false, tr("Enter a title."));
      title->setFocus();
    } else actions->create(this);
  });
  layout->setSpacing(14);
  resize(560, 326);
  title->setFocus();
}

void NewAsset::append(QStringList files) {
  for (auto& path : files) {
    auto* item = new QTreeWidgetItem(QStringList{QFileInfo(path).fileName(), tr("Checking…")});
    list->insertTopLevelItem(list->topLevelItemCount() - 1, item);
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
  form->setEnabled(!active);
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
    QMessageBox box(QMessageBox::Question, windowTitle(), tr("Discard this new asset?"), QMessageBox::NoButton, this);
    box.setObjectName("discardAsset");
    auto* keep = box.addButton(tr("Keep editing"), QMessageBox::RejectRole);
    auto* discard = box.addButton(tr("Discard"), QMessageBox::DestructiveRole);
    box.setDefaultButton(keep);
    box.exec();
    if (box.clickedButton() != discard) return;
  }
  QDialog::reject();
}
