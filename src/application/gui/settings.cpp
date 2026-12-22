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
#include <QToolTip>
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
    tips = new QCheckBox(tr("Show tooltips"), this);
    tips->setObjectName("showTooltips");
    tips->setChecked(config.data.show_tooltips);
    tips->setEnabled(editable);
    form->addRow(tips);
    if (!config.canSave(File::ui)) form->addRow(new QLabel(tr("Appearance is read-only."), this));
  }

  QCheckBox* tips;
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
      return box;
    };
    check(0, tr("Title"), &app::CardFields::title);
    check(1, tr("Formats"), &app::CardFields::formats);
    check(2, tr("File count"), &app::CardFields::file_count);
    check(3, tr("Size"), &app::CardFields::size);
    cardTips = check(4, tr("Card tooltips"), &app::CardFields::tooltips);
    cardTips->setObjectName("cardTooltips");
    explanation = new QLabel(tr("Enable Show tooltips in Appearance to use card tooltips."), options);
    explanation->setWordWrap(true);
    grid->addWidget(explanation, 3, 0, 1, 2);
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
  void enableTips(bool enabled) {
    cardTips->setEnabled(enabled);
    explanation->setVisible(!enabled);
  }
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
  }
  bool tags;
  int selected = 1;
  std::array<QSpinBox*, 3> boxes{};
  QLabel *error, *sample, *explanation;
  QCheckBox* cardTips;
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
      emit bindingsChanged();
    });
    connect(reset, &QPushButton::clicked, this, [this] {
      keys.erase(id(tree->currentItem()));
      refreshKeys();
      emit bindingsChanged();
    });
    tree->setCurrentItem(tree->topLevelItem(0));
  }

  std::map<std::string, std::string> keys;
signals:
  void bindingsChanged();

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
  dialog.setObjectName("settingsDialog");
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

  const auto addPage = [&](QWidget* page, const char* name) {
    page->setObjectName(QString::fromLatin1(name));
    navigation->addItem(page->windowTitle());
    pages->addWidget(page);
  };
  const bool appearanceEditable = available("theme.system");
  const bool keysEditable = !options.safe && config.canSave(File::keybindings);
  const QList<QAction*> themes{actions.at("theme.system"), actions.at("theme.light"), actions.at("theme.dark")};
  auto* appearance = new AppearancePage(config, appearanceEditable, themes);
  addPage(appearance, "settingsAppearance");
  auto* catalogPage = new CatalogPage(*catalog, config.data.thumbnail_sizes, appearanceEditable);
  addPage(catalogPage, "settingsCatalog");
  catalogPage->enableTips(appearance->tips->isChecked());
  connect(appearance->tips, &QCheckBox::toggled, catalogPage, &CatalogPage::enableTips);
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
  addPage(preview, "settingsPreview");
  auto* shortcuts = new KeyboardPage(config, keysEditable, commands);
  addPage(shortcuts, "settingsKeyboard");
  navigation->setFixedWidth(navigation->sizeHintForColumn(0) + 2 * navigation->fontMetrics().height());
  navigation->setCurrentRow(previewPage ? pages->indexOf(preview) : keyboard ? pages->indexOf(shortcuts) : pages->indexOf(appearance));
  using Box = QDialogButtonBox;
  auto* buttons = new Box(Box::Ok | Box::Cancel | Box::Apply, &dialog);
  layout->addWidget(buttons);
  auto* apply = buttons->button(Box::Apply);
  const auto refreshButtons = [&] {
    const bool valid = app::valid_sizes(catalogPage->values());
    const bool dirty = appearanceEditable &&
        (appearance->selectedTheme() != config.data.theme ||
         appearance->tips->isChecked() != config.data.show_tooltips ||
         catalogPage->values() != config.data.thumbnail_sizes ||
         catalogPage->fields != catalog->cardFields() || catalogPage->rowHeight() != catalog->rowHeight() ||
         current.preview_background != background->currentData().toString().toStdString() ||
         current.preview_fit != fit->isChecked());
    buttons->button(Box::Ok)->setEnabled(valid && (appearanceEditable || keysEditable));
    apply->setEnabled(valid && (dirty || (keysEditable && shortcuts->keys != config.data.keys)));
  };
  const auto commit = [&] {
    if (appearanceEditable) {
      if (config.data.theme != appearance->selectedTheme()) {
        config.data.theme = appearance->selectedTheme();
        applyTheme();
      }
      config.data.show_tooltips = appearance->tips->isChecked();
      if (!config.data.show_tooltips) QToolTip::hideText();
      config.data.thumbnail_sizes = catalogPage->values();
      config.data.invalid_sizes = false;
      defaults.thumbnail_size = config.data.thumbnail_sizes[1];
      catalog->updatePresets();
      catalog->setCardFields(catalogPage->fields);
      catalog->setRowHeight(catalogPage->rowHeight());
      current.preview_background = background->currentData().toString().toStdString();
      current.preview_fit = fit->isChecked();
      catalog->inspector->appearance(current.preview_background, current.preview_fit);
      config.data.last_layout = capture();
      save(File::ui);
    }
    if (keysEditable && config.data.keys != shortcuts->keys) {
      config.data.keys = shortcuts->keys;
      save(File::keybindings);
    }
    refresh();
    refreshButtons();
  };
  for (auto* box : pages->findChildren<QCheckBox*>())
    connect(box, &QCheckBox::toggled, buttons, refreshButtons);
  for (auto* combo : pages->findChildren<QComboBox*>())
    connect(combo, &QComboBox::currentIndexChanged, buttons, refreshButtons);
  for (auto* spin : catalogPage->findChildren<QSpinBox*>())
    connect(spin, &QSpinBox::valueChanged, buttons, refreshButtons);
  connect(shortcuts, &KeyboardPage::bindingsChanged, buttons, refreshButtons);
  refreshButtons();
  connect(apply, &QPushButton::clicked, &dialog, commit);
  connect(buttons, &Box::accepted, &dialog, &QDialog::accept);
  connect(&dialog, &QDialog::accepted, buttons, commit);
  connect(buttons, &Box::rejected, &dialog, &QDialog::reject);
  dialog.exec();
}

#include "settings.moc"
