#include "window_rules.hpp"
#ifdef AM_GUI_CONTAINER
#include "inspector.hpp"
#include <QFormLayout>
#endif
#include "window.hpp"
#include "job_center.hpp"
#include "catalog.hpp"
#include "translations.hpp"
#include <QDesktopServices>
#include <QLineEdit>
#include <QDir>
#include <QUrl>
#include <QLocale>
#include <QStatusBar>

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
  AppearancePage(const Settings& config, bool editable, bool safe, const QList<QAction*>& choices) {
    setWindowTitle(tr("Appearance"));
    auto* sections = new QVBoxLayout(this);
    rules::applySpacing(sections);
    rules::addSection(sections, tr("Colors and language"));
    auto* form = new QFormLayout;
    rules::applySpacing(form, 0);
    sections->addLayout(form);
    theme = new QComboBox(this);
    for (const auto* action : choices)
      theme->addItem(action->text().remove('&'), action->objectName().section('.', 1));
    theme->setCurrentIndex(theme->findData(QString::fromStdString(config.data.theme)));
    theme->setEnabled(editable);
    form->addRow(tr("&Theme"), theme);
    language = new QComboBox(this);
    language->setObjectName("language");
    const auto choicesByTag = languages(config.location, safe);
    for (auto it = choicesByTag.cbegin(); it != choicesByTag.cend(); ++it) {
      const QLocale locale(it.key());
      auto name = locale.nativeLanguageName();
      if (name.isEmpty() || locale.language() == QLocale::C) name = it.key();
      else if (it.key().contains('-') || it.key().contains('_')) name += " (" + it.key() + ")";
      language->addItem(it.value() ? tr("%1 (external)").arg(name) : tr("%1 (built-in)").arg(name), it.key());
    }
    const int index = language->findData(QString::fromStdString(config.data.language));
    language->setCurrentIndex(index >= 0 ? index : language->findData("en"));
    language->setEnabled(editable);
    form->addRow(tr("&Language"), language);
    form->addRow(QString(), new QLabel(restartHint(), this));
    rules::addSection(sections, tr("Panels"));
    auto* layoutGroup = new QWidget(this);
    layoutGroup->setObjectName("dockLayout");
    layoutGroup->setEnabled(editable);
    auto* layout = new QVBoxLayout(layoutGroup);
    rules::applySpacing(layout, 0);
    navigation = new QCheckBox(tr("Navigation extends to bottom"), layoutGroup);
    navigation->setChecked(config.data.navigation_to_bottom);
    layout->addWidget(navigation);
    panels = new QCheckBox(tr("Side panels extend to bottom"), layoutGroup);
    panels->setChecked(config.data.side_panels_to_bottom);
    layout->addWidget(panels);
    sections->addWidget(layoutGroup);
    rules::addSection(sections, tr("Hints"));
    tips = new QCheckBox(tr("Show tooltips"), this);
    tips->setObjectName("showTooltips");
    tips->setChecked(config.data.show_tooltips);
    tips->setEnabled(editable);
    sections->addWidget(tips);
    if (!config.canSave(File::ui)) sections->addWidget(new QLabel(tr("Appearance is read-only."), this));
    sections->addStretch();
  }

  QCheckBox *tips, *navigation, *panels;
  QComboBox *language;
  static QString restartHint() { return tr("Restart the program to apply"); }
  std::string selectedLanguage() const { return language->currentData().toString().toStdString(); }
  std::string selectedTheme() const { return theme->currentData().toString().toStdString(); }
private:
  QComboBox* theme;
};

class CatalogPage final : public QWidget {
  Q_OBJECT
public:
  CatalogPage(const Catalog& catalog, const app::UserConfig& config, bool editable)
      : fields(catalog.cardFields()), tags(catalog.tagsVisible()) {
    setWindowTitle(tr("Catalog"));
    auto* row = new QHBoxLayout(this);
    rules::applySpacing(row);
    auto* controls = new QGridLayout;
    row->addLayout(controls);
    auto* group = new QGroupBox(tr("Thumbnail sizes"), this);
    group->setObjectName("thumbnailSizes");
    controls->addWidget(group, 0, 0);
    auto* form = new QFormLayout(group);
    const QStringList names{tr("&Small"), tr("&Medium"), tr("&Large")};
    for (int i = 0; i < 3; ++i) {
      auto* spin = boxes[i] = new QSpinBox(group);
      spin->setRange(app::min_thumbnail, app::max_thumbnail);
      spin->setSuffix(tr(" px"));
      spin->setValue(config.thumbnail_sizes[i]);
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
    controls->addWidget(options, 1, 0, 1, 2);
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
    controls->setRowStretch(2, 1);
    auto* rows = new QGroupBox(tr("Table row heights"), this);
    rows->setObjectName("rowHeights");
    controls->addWidget(rows, 0, 1);
    auto* table = new QFormLayout(rows);
    const auto labels = Catalog::heightLabels();
    heightBox = new QComboBox(rows);
    for (int i = 0; i < 3; ++i) {
      auto* spin = rowBoxes[i] = new QSpinBox(rows);
      spin->setRange(app::min_row_height, app::max_thumbnail);
      spin->setSuffix(tr(" px"));
      spin->setValue(config.table_row_heights[i]);
      table->addRow(labels[i], spin);
      heightBox->addItem(labels[i]);
      connect(spin, &QSpinBox::valueChanged, this, &CatalogPage::updateHeights);
    }
    rowError = new QLabel(tr("Use increasing heights from %1 to %2 px.")
                               .arg(app::min_row_height).arg(app::max_thumbnail), rows);
    rowError->setWordWrap(true);
    table->addRow(rowError);
    auto* resetRows = new QPushButton(tr("Restore defaults"), rows);
    resetRows->setAutoDefault(false);
    table->addRow(resetRows);
    connect(resetRows, &QPushButton::clicked, this, [this] {
      for (int i = 0; i < 3; ++i) rowBoxes[i]->setValue(app::table_heights[i]);
    });
    updateHeights();
    int index = heightBox->findData(catalog.rowHeight());
    if (index < 0) {
      // Keep a legacy pixel value when applying unrelated settings.
      for (int i = 0; i < 3; ++i)
        if (catalog.rowHeight() == app::table_heights[i]) legacyIndex = i;
      heightBox->addItem(tr("%1 px").arg(catalog.rowHeight()), catalog.rowHeight());
      index = 3;
    }
    heightBox->setCurrentIndex(index);
    table->addRow(tr("Table row &height"), heightBox);
    auto* preview = new QGroupBox(tr("Card preview"), this);
    auto* layout = new QVBoxLayout(preview);
    sample = new QLabel(preview);
    sample->setObjectName("sampleCard");
    sample->installEventFilter(this);
    sample->setAlignment(Qt::AlignCenter);
    // Keep space for the default card when the previous page needed less height.
    const auto card = Catalog::sampleCard(*this, app::default_thumbnail_sizes[1], fields, tags);
    sample->setMinimumSize(card.deviceIndependentSize().toSize());
    sample->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);
    layout->addWidget(sample);
    auto* side = new QVBoxLayout;
    row->addLayout(side, 1);
    side->addWidget(preview, 1);
    side->addWidget(previewSettings = new QGroupBox(tr("Preview")));
    previewSettings->setObjectName("settingsPreview");
    updatePreview();
    setEnabled(editable);
  }

  app::ThumbnailSizes values() const { return {boxes[0]->value(), boxes[1]->value(), boxes[2]->value()}; }
  app::RowHeights heights() const { return {rowBoxes[0]->value(), rowBoxes[1]->value(), rowBoxes[2]->value()}; }
  int rowHeight() const { return heightBox->currentData().toInt(); }
  QGroupBox* previewSettings;
  app::CardFields fields;
signals:
  void invalidInput(const QString&);
public:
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
  void updateHeights() {
    const auto values = heights();
    if (!app::valid_heights(values) && rowError->isHidden()) emit invalidInput(rowError->text());
    rowError->setVisible(!app::valid_heights(values));
    const auto labels = Catalog::heightLabels();
    for (int i = 0; i < 3; ++i) {
      heightBox->setItemText(i, tr("%1 (%2 px)").arg(labels[i]).arg(values[i]));
      heightBox->setItemData(i, values[i]);
    }
    if (heightBox->count() > 3) {
      if (heightBox->currentIndex() == 3) heightBox->setCurrentIndex(legacyIndex);
      heightBox->removeItem(3);
    }
  }
  void updatePreview() {
    if (!app::valid_sizes(values()) && error->isHidden()) emit invalidInput(error->text());
    error->setVisible(!app::valid_sizes(values()));
    auto pixmap = Catalog::sampleCard(*this, boxes[selected]->value(), fields, tags);
    const QSize bounds = sample->size() * pixmap.devicePixelRatio();
    if (!bounds.isEmpty() && (pixmap.width() > bounds.width() || pixmap.height() > bounds.height()))
      pixmap = pixmap.scaled(bounds, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    sample->setPixmap(pixmap);
  }
  bool tags;
  int selected = 1;
  int legacyIndex = 0;
  std::array<QSpinBox*, 3> boxes{}, rowBoxes{};
  QLabel* rowError;
  QLabel *error, *sample, *explanation;
  QCheckBox* cardTips;
  QComboBox* heightBox;
};

class KeyboardPage final : public QWidget {
  Q_OBJECT
public:
  KeyboardPage(const Settings& config, bool editable, bool table, const am::automation::CommandRegistry& registry)
      : keys(config.data.keys), commands(registry) {
    setWindowTitle(tr("Keyboard"));
    auto* layout = new QVBoxLayout(this);
    rules::applySpacing(layout);
    rules::addSection(layout, tr("Keyboard shortcuts"));
    tree = new QTreeWidget(this);
    tree->setAccessibleName(tr("Command"));
    tree->setRootIsDecorated(false);
    tree->setHeaderLabels({tr("Command"), tr("Shortcut"), tr("Source"), tr("Status")});
    tree->header()->setSectionResizeMode(QHeaderView::ResizeToContents);
    layout->addWidget(tree);
    editor = new QKeySequenceEdit(this);
    editor->setAccessibleName(tr("Shortcut"));
    if (auto* line = editor->findChild<QLineEdit*>()) line->setAccessibleName(editor->accessibleName());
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
      auto* item = new QTreeWidgetItem(tree, {commandPath(*command, table)});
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
  auto* layout = new QVBoxLayout(&dialog);
  rules::applySpacing(layout);
  if (options.safe) layout->addWidget(new QLabel(tr("Safe mode: settings are read-only"), &dialog));
  auto* body = new QHBoxLayout();
  layout->addLayout(body, 1);
  auto* navigation = new QListWidget(&dialog);
  navigation->setAccessibleName(dialog.windowTitle());
  auto* pages = new QStackedWidget(&dialog);
  // Inactive pages (especially Catalog) must not push the current form off screen.
  pages->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
  body->addWidget(navigation);
  body->addWidget(pages, 1);
  rules::applySpacing(body, 0);
  body->setSpacing(rules::margin);
  connect(navigation, &QListWidget::currentRowChanged, pages, &QStackedWidget::setCurrentIndex);

  const auto addPage = [&](QWidget* page, const char* name) {
    // The dialog already supplies the outer margin on all four sides.
    page->layout()->setContentsMargins(0, 0, 0, 0);
    page->setObjectName(QString::fromLatin1(name));
    navigation->addItem(page->windowTitle());
    pages->addWidget(page);
  };
  const bool appearanceEditable = available("theme.system");
  const bool keysEditable = !options.safe && config.canSave(File::keybindings);
  const QList<QAction*> themes{actions.at("theme.system"), actions.at("theme.light"), actions.at("theme.dark")};
  auto* appearance = new AppearancePage(config, appearanceEditable, options.safe, themes);
  addPage(appearance, "settingsAppearance");
  auto* catalogPage = new CatalogPage(*catalog, config.data, appearanceEditable);
  addPage(catalogPage, "settingsCatalog");
  connect(catalogPage, &CatalogPage::invalidInput, this, [this](const QString& text) {
    recordMessage(text, am::log::Level::warning);
  });
  catalogPage->enableTips(appearance->tips->isChecked());
  connect(appearance->tips, &QCheckBox::toggled, catalogPage, &CatalogPage::enableTips);
  app::Workspace current;
  catalog->inspector->capture(current);
  auto* preview = catalogPage->previewSettings;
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
  auto* shortcuts = new KeyboardPage(config, keysEditable, catalog->isTable(), commands);
  addPage(shortcuts, "settingsKeyboard");
  auto* general = new QWidget;
  general->setWindowTitle(tr("General"));
  auto* sections = new QVBoxLayout(general);
  rules::applySpacing(sections);
  rules::addSection(sections, tr("Editing"));
  auto* editing = new QFormLayout;
  rules::applySpacing(editing, 0);
  sections->addLayout(editing);
  auto* timing = new QComboBox(general);
  timing->setObjectName("writeTiming");
  timing->addItem(tr("When leaving the asset"), "on_leave");
  timing->addItem(tr("Manually"), "manual");
  timing->setCurrentIndex(timing->findData(QString::fromStdString(config.data.write_changes)));
  timing->setEnabled(appearanceEditable);
  editing->addRow(tr("&Write changes"), timing);
  auto* askTrash = new QCheckBox(tr("Ask before moving assets to Trash"), general);
  askTrash->setObjectName("askBeforeTrash");
  askTrash->setChecked(config.data.ask_before_trash);
  askTrash->setEnabled(appearanceEditable);
  editing->addRow(askTrash);
  rules::addSection(sections, tr("Job history"));
  auto* history = new QFormLayout;
  rules::applySpacing(history, 0);
  sections->addLayout(history);
  auto* days = new QSpinBox;
  days->setObjectName("jobHistoryDays");
  days->setAccessibleName(tr("Job history"));
  days->setRange(0, std::numeric_limits<int>::max());
  days->setSuffix(tr(" days"));
  days->setSpecialValueText(tr("Keep all"));
  days->setValue(config.data.job_history_days);
  days->setEnabled(appearanceEditable);
  history->addRow(tr("Keep finished jobs"), days);
  auto* retention = new QLabel(tr("Set to zero to keep all jobs. Imports and errors are always kept."));
  retention->setWordWrap(true);
  history->addRow(QString(), retention);
  rules::addSection(sections, tr("Diagnostic log"));
  auto* logging = new QFormLayout;
  rules::applySpacing(logging, 0);
  sections->addLayout(logging);
  auto* enabled = new QCheckBox(tr("Write diagnostic log"));
  enabled->setObjectName("loggingEnabled");
  enabled->setChecked(config.data.logging_enabled);
  enabled->setEnabled(appearanceEditable && !options.noLog && options.logDir.isEmpty());
  logging->addRow(enabled);
  auto* detailed = new QCheckBox(tr("Detailed log (debug)"));
  detailed->setObjectName("loggingDetailed");
  detailed->setChecked(config.data.logging_detailed);
  auto updateLevel = [=, this] {
    detailed->setEnabled(appearanceEditable && !options.noLog && options.logLevel.isEmpty() &&
                         (enabled->isChecked() || !options.logDir.isEmpty()));
  };
  connect(enabled, &QCheckBox::toggled, detailed, updateLevel);
  updateLevel();
  logging->addRow(detailed);
  if (options.noLog || !options.logDir.isEmpty() || !options.logLevel.isEmpty())
    logging->addRow(new QLabel(tr("Startup options override the corresponding log settings.")));
  auto* folder = new QLineEdit(QDir::toNativeSeparators(logDirectory));
  folder->setReadOnly(true);
  folder->setCursorPosition(0);
  rules::displayPath(folder);
  folder->setAccessibleName(tr("Log folder"));
  auto* folderRow = new QHBoxLayout;
  folderRow->addWidget(folder, 1);
  logging->addRow(tr("Log folder"), folderRow);
  auto* open = new QPushButton(tr("Open Folder"));
  open->setEnabled(!logDirectory.isEmpty());
  connect(open, &QPushButton::clicked, this, [this] {
    if (!QDir(logDirectory).exists() || !QDesktopServices::openUrl(QUrl::fromLocalFile(logDirectory)))
      warn(tr("Cannot open the log folder."));
  });
  folderRow->addWidget(open);
  sections->addStretch();
  addPage(general, "settingsGeneral");

  const bool programsEditable = !options.safe && config.canSave(File::applications);
  auto* applications = new programs::Page(this, programsEditable);
  addPage(applications,"settingsApplications");
  auto* libraries = new QWidget;
  libraries->setWindowTitle(tr("Libraries"));
  auto* libraryLayout = new QVBoxLayout(libraries);
  rules::applySpacing(libraryLayout);
  rules::addSection(libraryLayout, tr("Startup and order"));
  auto* start = new QComboBox;
  start->setObjectName("startupLibrary");
  start->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
  start->setAccessibleName(tr("Open at startup"));
  start->setEnabled(appearanceEditable);
  auto* startup = new QFormLayout;
  startup->addRow(tr("Open at startup"), start);
  libraryLayout->addLayout(startup);
  auto* list = new QListWidget;
  list->setObjectName("connectedLibraries");
  list->setAccessibleName(tr("Connected libraries"));
  list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  list->setTextElideMode(Qt::ElideMiddle);
  auto* empty = rules::emptyHint(list->viewport(), tr("Connected libraries will appear here. Choose Connect… to add a library."));
  empty->setObjectName("emptyLibraries");
  libraryLayout->addWidget(list, 1);
  auto* controls = new QHBoxLayout;
  auto button = [&](QString text, const char* name) {
    auto* control = new QPushButton(text);
    control->setObjectName(name);
    control->setAutoDefault(false);
    controls->addWidget(control);
    return control;
  };
  auto* add = button(tr("Connect…"), "connectLibrary");
  auto* remove = button(tr("Disconnect"), "disconnectLibrary");
  auto* up = button(tr("Move Up"), "libraryUp");
  auto* down = button(tr("Move Down"), "libraryDown");
  controls->addStretch();
  libraryLayout->addLayout(controls);
  auto* hint = new QLabel(tr("The current library stays first. List changes take effect immediately. Disconnect keeps all files."));
  hint->setWordWrap(true);
  libraryLayout->addWidget(hint);
  const bool editable = !options.safe && config.canSave(File::libraries);
  auto updateButtons = [=] {
    const int index = list->currentRow();
    add->setEnabled(editable);
    remove->setEnabled(editable && index >= 0);
    up->setEnabled(editable && index > 1);
    down->setEnabled(editable && index > 0 && index + 1 < list->count());
  };
  connect(list, &QListWidget::currentRowChanged, libraries, updateButtons);
  auto populate = [=, this] {
    const auto selected = list->currentItem() ? list->currentItem()->data(Qt::UserRole).toString() : QString();
    const auto choice = start->count() ? start->currentData().toString() : QString::fromStdString(config.data.startup_library);
    QSignalBlocker block(start);
    start->clear();
    start->addItem(tr("Last current library"), QStringLiteral(""));
    start->addItem(tr("Start page"), QStringLiteral("start"));
    list->clear();
    for (const auto& ref : config.libraries.entries) {
      const auto id = QString::fromStdString(ref.library_id);
      auto path = QString::fromStdU16String(ref.path.u16string());
      auto name = ref.name.empty() ? QDir(path).dirName() : QString::fromStdString(ref.name);
      start->addItem(name, id);
      if (id == libraryId) name = tr("%1 (current)").arg(name);
      else if (auto reason = connections->reason(ref.library_id); !reason.isEmpty()) name += " — " + reason;
      auto* row = new QListWidgetItem(name + "\n" + QDir::toNativeSeparators(path), list);
      row->setData(Qt::UserRole, id);
      row->setToolTip(row->text());
      if (selected == id) list->setCurrentItem(row);
    }
    if (list->currentRow() < 0 && list->count()) list->setCurrentRow(0);
    empty->setVisible(!list->count());
    start->setCurrentIndex(std::max(0, start->findData(choice)));
    updateButtons();
  };
  connect(connections, &Connections::changed, libraries, populate);
  connect(add, &QPushButton::clicked, libraries, [this] { connectLibrary(); });
  connect(remove, &QPushButton::clicked, libraries, [this, list] {
    if (auto* item = list->currentItem()) disconnectLibrary(item->data(Qt::UserRole).toString().toStdString());
  });
  for (auto* control : {up, down}) {
    connect(control, &QPushButton::clicked, libraries, [this, list, delta = control == up ? -1 : 1] {
      auto& refs = config.libraries.entries;
      const int i = list->currentRow();
      if (i <= 0 || i + delta <= 0 || i + delta >= static_cast<int>(refs.size())) return;
      std::swap(refs[i], refs[i + delta]);
      saveList();
    });
  }
  populate();
  addPage(libraries, "settingsLibraries");
  for (auto* layoutForm : pages->findChildren<QFormLayout*>())
    layoutForm->setFieldGrowthPolicy(QFormLayout::FieldsStayAtSizeHint);
  for (auto* control : pages->findChildren<QPushButton*>())
    control->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
  start->setMinimumContentsLength(int(tr("Last current library").size()));
  start->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
  // Other settings pages can request more space than a small display provides.
  const auto fitPage = [pages] {
    pages->setMinimumSize(pages->currentWidget()->minimumSizeHint());
    pages->window()->layout()->activate();
  };
  connect(pages, &QStackedWidget::currentChanged, pages, fitPage);
  navigation->setFixedWidth(navigation->sizeHintForColumn(0) + 2 * navigation->fontMetrics().height());
  navigation->setCurrentRow(previewPage ? pages->indexOf(catalogPage) : keyboard ? pages->indexOf(shortcuts) : pages->indexOf(appearance));
  fitPage();  // The first page is already current when the signal is connected.
  using Box = QDialogButtonBox;
  auto* buttons = new Box(Box::Ok | Box::Cancel | Box::Apply, &dialog);
  layout->addWidget(buttons);
  auto* apply = buttons->button(Box::Apply);
  const auto refreshButtons = [&] {
    const bool valid = app::valid_sizes(catalogPage->values()) && app::valid_heights(catalogPage->heights());
    const bool dirty = appearanceEditable &&
        (appearance->selectedTheme() != config.data.theme || timing->currentData().toString().toStdString() != config.data.write_changes ||
         start->currentData().toString().toStdString() != config.data.startup_library ||
         days->value() != config.data.job_history_days ||
         enabled->isChecked() != config.data.logging_enabled ||
         detailed->isChecked() != config.data.logging_detailed ||
         appearance->selectedLanguage() != config.data.language ||
         askTrash->isChecked() != config.data.ask_before_trash ||
         appearance->tips->isChecked() != config.data.show_tooltips ||
         appearance->navigation->isChecked() != config.data.navigation_to_bottom ||
         appearance->panels->isChecked() != config.data.side_panels_to_bottom ||
         catalogPage->heights() != config.data.table_row_heights ||
         catalogPage->values() != config.data.thumbnail_sizes ||
         catalogPage->fields != catalog->cardFields() || catalogPage->rowHeight() != catalog->rowHeight() ||
         current.preview_background != background->currentData().toString().toStdString() ||
         current.preview_fit != fit->isChecked());
    buttons->button(Box::Ok)->setEnabled(valid && (appearanceEditable || keysEditable || programsEditable));
    apply->setEnabled(valid && (dirty || (keysEditable && shortcuts->keys != config.data.keys) ||
                               (programsEditable && applications->data != config.data.applications)));
  };
  const auto commit = [&] {
    if (appearanceEditable) {
      config.data.startup_library = start->currentData().toString().toStdString();
      config.data.job_history_days = days->value();
      jobsWindow->retentionChanged(days->value());
      if (enabled->isChecked() != config.data.logging_enabled || detailed->isChecked() != config.data.logging_detailed) {
        config.data.logging_enabled = enabled->isChecked();
        config.data.logging_detailed = detailed->isChecked();
        configureLog();
      }
      if (config.data.theme != appearance->selectedTheme()) {
        config.data.theme = appearance->selectedTheme();
        applyTheme();
      }
      if (config.data.language != appearance->selectedLanguage()) {
        config.data.language = appearance->selectedLanguage();
        statusBar()->showMessage(AppearancePage::restartHint());
      }
      config.data.ask_before_trash = askTrash->isChecked();
      config.data.write_changes = timing->currentData().toString().toStdString();
      config.data.show_tooltips = appearance->tips->isChecked();
      if (!config.data.show_tooltips) QToolTip::hideText();
      config.data.navigation_to_bottom = appearance->navigation->isChecked();
      config.data.side_panels_to_bottom = appearance->panels->isChecked();
      applyCorners();
      config.data.table_row_heights = catalogPage->heights();
      config.data.invalid_heights = false;
      defaults.table_row_height = config.data.table_row_heights.front();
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
    if (programsEditable && applications->data != config.data.applications) {
      config.data.applications = applications->data;
      save(File::applications);
    }
    AM_LOG(debug, "gui", "settings.apply", "Settings applied");
    refresh();
    refreshButtons();
  };
  for (auto* box : pages->findChildren<QCheckBox*>())
    connect(box, &QCheckBox::toggled, buttons, refreshButtons);
  for (auto* combo : pages->findChildren<QComboBox*>())
    connect(combo, &QComboBox::currentIndexChanged, buttons, refreshButtons);
  connect(days, &QSpinBox::valueChanged, buttons, refreshButtons);
  for (auto* spin : catalogPage->findChildren<QSpinBox*>())
    connect(spin, &QSpinBox::valueChanged, buttons, refreshButtons);
  connect(applications, &programs::Page::changed, buttons, refreshButtons);
  connect(shortcuts, &KeyboardPage::bindingsChanged, buttons, refreshButtons);
  refreshButtons();
  connect(apply, &QPushButton::clicked, &dialog, commit);
  connect(buttons, &Box::accepted, &dialog, &QDialog::accept);
  connect(&dialog, &QDialog::accepted, buttons, commit);
  connect(buttons, &Box::rejected, &dialog, &QDialog::reject);
  logging->setFieldGrowthPolicy(QFormLayout::ExpandingFieldsGrow);
  rules::sizeToContents(dialog, rules::workWidth);
  if (previewPage) background->setFocus();
  dialog.exec();
}

#include "settings.moc"
