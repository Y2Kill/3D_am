#include "window.hpp"

#include <QAction>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHeaderView>
#include <QKeySequenceEdit>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QStackedWidget>
#include <QStyle>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace {
class AppearancePage final : public QWidget {
  Q_OBJECT
public:
  AppearancePage(const Settings& config, bool editable, const QList<QAction*>& choices) {
    setWindowTitle(tr("Appearance"));
    auto* form = new QFormLayout(this);
    theme = new QComboBox(this);
    for (const auto* action : choices)
      theme->addItem(action->text(), action->objectName().section('.', 1));
    theme->setCurrentIndex(theme->findData(QString::fromStdString(config.data.theme)));
    theme->setEnabled(editable);
    form->addRow(tr("&Theme"), theme);
    if (!config.canSave(File::ui)) form->addRow(new QLabel(tr("Appearance is read-only."), this));
  }

  std::string selectedTheme() const { return theme->currentData().toString().toStdString(); }
private:
  QComboBox* theme;
};

class KeyboardPage final : public QWidget {
  Q_OBJECT
public:
  KeyboardPage(const Settings& config, bool editable, const am::automation::CommandRegistry& registry)
      : keys(config.data.keys), commands(registry) {
    setWindowTitle(tr("Keyboard"));
    auto* layout = new QVBoxLayout(this);
    tree = new QTreeWidget(this);
    tree->setRootIsDecorated(false);
    tree->setHeaderLabels({tr("Command"), tr("Shortcut"), tr("Source"), tr("Status")});
    tree->header()->setSectionResizeMode(QHeaderView::ResizeToContents);
    layout->addWidget(tree);
    editor = new QKeySequenceEdit(this);
    auto* row = new QHBoxLayout();
    auto* assign = new QPushButton(tr("Assign"), this);
    auto* reset = new QPushButton(tr("Reset"), this);
    row->addWidget(editor, 1);
    row->addWidget(assign);
    row->addWidget(reset);
    layout->addLayout(row);
    editor->setEnabled(editable);
    assign->setEnabled(editable);
    reset->setEnabled(editable);
    if (!config.canSave(File::keybindings))
      layout->addWidget(new QLabel(tr("Keyboard shortcuts are read-only."), this));
    for (const auto* command : commands.all()) {
      auto* item = new QTreeWidgetItem(tree, {commandPath(*command)});
      item->setData(0, Qt::UserRole, QString::fromStdString(command->id));
    }
    connect(tree, &QTreeWidget::currentItemChanged, this, &KeyboardPage::refreshKeys);
    connect(assign, &QPushButton::clicked, this, [this] {
      keys[id(tree->currentItem())] = editor->keySequence().toString(QKeySequence::PortableText).toStdString();
      refreshKeys();
    });
    connect(reset, &QPushButton::clicked, this, [this] {
      keys.erase(id(tree->currentItem()));
      refreshKeys();
    });
    tree->setCurrentItem(tree->topLevelItem(0));
  }

  std::map<std::string, std::string> keys;

private:
  static std::string id(const QTreeWidgetItem* item) { return item->data(0, Qt::UserRole).toString().toStdString(); }
  void refreshKeys() {
    const auto bindings = resolveKeys(commands.all(), keys);
    for (int i = 0; i < tree->topLevelItemCount(); ++i) {
      auto* item = tree->topLevelItem(i);
      const auto& key = bindings.at(id(item));
      item->setText(1, key.effective.toString(QKeySequence::NativeText));
      item->setText(2, key.custom ? tr("User") : tr("Default"));
      item->setText(3, key.conflict ? tr("Conflict: %1").arg(key.assigned.toString()) : QString());
      item->setIcon(3, key.conflict ? style()->standardIcon(QStyle::SP_MessageBoxWarning) : QIcon());
    }
    if (auto* item = tree->currentItem()) editor->setKeySequence(bindings.at(id(item)).assigned);
  }
  const am::automation::CommandRegistry& commands;
  QTreeWidget* tree;
  QKeySequenceEdit* editor;
};
}  // namespace

void MainWindow::settingsDialog(bool keyboard) {
  QDialog dialog(this);
  dialog.setWindowTitle(tr("Settings"));
  dialog.resize(850, 520);
  auto* layout = new QVBoxLayout(&dialog);
  if (options.safe) layout->addWidget(new QLabel(tr("Safe mode: settings are read-only"), &dialog));
  auto* body = new QHBoxLayout();
  layout->addLayout(body, 1);
  auto* navigation = new QListWidget(&dialog);
  auto* pages = new QStackedWidget(&dialog);
  body->addWidget(navigation);
  body->addWidget(pages, 1);
  connect(navigation, &QListWidget::currentRowChanged, pages, &QStackedWidget::setCurrentIndex);

  const auto addPage = [&](auto* page, auto apply) {
    navigation->addItem(page->windowTitle());
    pages->addWidget(page);
    connect(&dialog, &QDialog::accepted, page, [page, apply] { apply(page); });
  };
  const bool appearanceEditable = available("theme.system");
  const bool keysEditable = !options.safe && config.canSave(File::keybindings);
  const QList<QAction*> themes{actions.at("theme.system"), actions.at("theme.light"), actions.at("theme.dark")};
  auto* appearance = new AppearancePage(config, appearanceEditable, themes);
  addPage(appearance, [this, appearanceEditable](AppearancePage* page) {
    const auto value = page->selectedTheme();
    if (appearanceEditable && config.data.theme != value) invoke("theme." + value);
  });
  auto* shortcuts = new KeyboardPage(config, keysEditable, commands);
  addPage(shortcuts, [this, keysEditable](KeyboardPage* page) {
    auto& keys = page->keys;
    if (keysEditable && config.data.keys != keys) {
      config.data.keys = std::move(keys);
      save(File::keybindings);
      refresh();
    }
  });
  navigation->setFixedWidth(navigation->sizeHintForColumn(0) + 2 * navigation->fontMetrics().height());
  navigation->setCurrentRow(keyboard ? pages->indexOf(shortcuts) : pages->indexOf(appearance));
  auto* buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, &dialog);
  buttons->button(QDialogButtonBox::Save)->setEnabled(appearanceEditable || keysEditable);
  layout->addWidget(buttons);
  connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
  connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
  dialog.exec();
}

#include "settings.moc"
