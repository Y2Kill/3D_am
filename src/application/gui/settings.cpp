#ifdef AM_GUI_CONTAINER
#include "inspector.hpp"
#include <QFormLayout>
#endif
#include "window.hpp"
#include "catalog.hpp"

#include <QCheckBox>
#include <QGroupBox>
#include <QSpinBox>

#include <QAction>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QEvent>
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

class CatalogPage final : public QWidget {
  Q_OBJECT
public:
  CatalogPage(const Catalog& catalog, const app::ThumbnailSizes& sizes, bool editable)
      : fields(catalog.cardFields()), tags(catalog.tagsVisible()) {
    setWindowTitle(tr("Catalog"));
    auto* row = new QHBoxLayout(this);
    auto* controls = new QVBoxLayout;
    row->addLayout(controls);
    auto* group = new QGroupBox(tr("Thumbnail sizes"), this);
    controls->addWidget(group);
    auto* form = new QFormLayout(group);
    const QStringList names{tr("&Small"), tr("&Medium"), tr("&Large")};
    for (int i = 0; i < 3; ++i) {
      auto* spin = boxes[i] = new QSpinBox(group);
      spin->setRange(app::min_thumbnail, app::max_thumbnail);
      spin->setSuffix(tr(" px"));
      spin->setValue(sizes[i]);
      form->addRow(names[i], spin);
      connect(spin, &QSpinBox::valueChanged, this, [this, i] {
        selected = i;
        updatePreview();
        emit validityChanged(app::valid_sizes(values()));
      });
    }
    error = new QLabel(tr("Use increasing sizes."), group);
    form->addRow(error);
    auto* reset = new QPushButton(tr("Restore defaults"), group);
    reset->setAutoDefault(false);
    form->addRow(reset);
    connect(reset, &QPushButton::clicked, this, [this] {
      for (int i = 0; i < 3; ++i) boxes[i]->setValue(app::default_thumbnail_sizes[i]);
      selected = 1;
      updatePreview();
    });

    auto* options = new QGroupBox(tr("Card fields"), this);
    controls->addWidget(options);
    auto* grid = new QGridLayout(options);
    const auto check = [&](int n, QString text, bool app::CardFields::*field) {
      auto* box = new QCheckBox(text, options);
      box->setChecked(fields.*field);
      grid->addWidget(box, n / 2, n % 2);
      connect(box, &QCheckBox::toggled, this, [this, field](bool on) {
        fields.*field = on;
        updatePreview();
      });
    };
    check(0, tr("Title"), &app::CardFields::title);
    check(1, tr("Formats"), &app::CardFields::formats);
    check(2, tr("File count"), &app::CardFields::file_count);
    check(3, tr("Size"), &app::CardFields::size);
    check(4, tr("Tooltips"), &app::CardFields::tooltips);
    auto* table = new QFormLayout;
    controls->addLayout(table);
    heightBox = new QComboBox(this);
    const auto labels = Catalog::heightLabels();
    for (int i = 0; i < labels.size(); ++i)
      heightBox->addItem(tr("%1 (%2 px)").arg(labels[i]).arg(app::table_heights[i]), app::table_heights[i]);
    heightBox->setCurrentIndex(heightBox->findData(catalog.rowHeight()));
    table->addRow(tr("Table row &height"), heightBox);
    controls->addStretch();
    auto* preview = new QGroupBox(tr("Card preview"), this);
    auto* layout = new QVBoxLayout(preview);
    sample = new QLabel(preview);
    sample->setObjectName("sampleCard");
    sample->installEventFilter(this);
    sample->setAlignment(Qt::AlignCenter);
    sample->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);
    layout->addWidget(sample);
    row->addWidget(preview, 1);
    updatePreview();
    setEnabled(editable);
  }

  app::ThumbnailSizes values() const { return {boxes[0]->value(), boxes[1]->value(), boxes[2]->value()}; }
  int rowHeight() const { return heightBox->currentData().toInt(); }
  app::CardFields fields;
signals:
  void validityChanged(bool valid);
protected:
  bool eventFilter(QObject* object, QEvent* event) override {
    if (object == sample && event->type() == QEvent::Resize) updatePreview();
    return QWidget::eventFilter(object, event);
  }
private:
  void updatePreview() {
    error->setVisible(!app::valid_sizes(values()));
    auto pixmap = Catalog::sampleCard(*this, boxes[selected]->value(), fields, tags);
    const QSize bounds = sample->size() * pixmap.devicePixelRatio();
    if (!bounds.isEmpty() && (pixmap.width() > bounds.width() || pixmap.height() > bounds.height()))
      pixmap = pixmap.scaled(bounds, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    sample->setPixmap(pixmap);
    sample->setToolTip(fields.tooltips ? tr("Studio chair") : QString());
  }
  bool tags;
  int selected = 1;
  std::array<QSpinBox*, 3> boxes{};
  QLabel *error, *sample;
  QComboBox* heightBox;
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

void MainWindow::settingsDialog(bool keyboard, bool previewPage) {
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
  auto* catalogPage = new CatalogPage(*catalog, config.data.thumbnail_sizes, appearanceEditable);
  addPage(catalogPage, [this, appearanceEditable](CatalogPage* selected) {
    if (!appearanceEditable) return;
    catalog->setCardFields(selected->fields);
    catalog->setRowHeight(selected->rowHeight());
    if (config.data.thumbnail_sizes != selected->values() || config.data.invalid_sizes) {
      config.data.thumbnail_sizes = selected->values();
      config.data.invalid_sizes = false;
      defaults.thumbnail_size = config.data.thumbnail_sizes[1];
      catalog->updatePresets();
      save(File::ui);
    }
  });
  app::Workspace current;
  catalog->inspector->capture(current);
  auto* preview = new QWidget;
  preview->setWindowTitle(tr("Preview"));
  preview->setEnabled(appearanceEditable);
  auto* form = new QFormLayout(preview);
  auto* background = new QComboBox;
  background->addItem(tr("Theme"), "theme");
  background->addItem(tr("Dark"), "dark");
  background->addItem(tr("Light"), "light");
  background->addItem(tr("Checkerboard"), "checkerboard");
  background->setCurrentIndex(background->findData(QString::fromStdString(current.preview_background)));
  form->addRow(tr("Background"), background);
  auto* fit = new QCheckBox(tr("Fit by default"));
  fit->setChecked(current.preview_fit);
  form->addRow(fit);
  addPage(preview, [this, appearanceEditable, background, fit](QWidget*) {
    if (appearanceEditable) catalog->inspector->appearance(background->currentData().toString().toStdString(), fit->isChecked());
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
  navigation->setCurrentRow(previewPage ? pages->indexOf(preview) : keyboard ? pages->indexOf(shortcuts) : pages->indexOf(appearance));
  auto* buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, &dialog);
  buttons->button(QDialogButtonBox::Save)->setEnabled(appearanceEditable || keysEditable);
  if (appearanceEditable)
    connect(catalogPage, &CatalogPage::validityChanged, buttons->button(QDialogButtonBox::Save), &QPushButton::setEnabled);
  layout->addWidget(buttons);
  connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
  connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
  dialog.exec();
}

#include "settings.moc"
