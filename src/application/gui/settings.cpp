#include "icons.hpp"
#include "edit_form.hpp"
#include "draft_queue.hpp"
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
#include <QKeyEvent>
#include <QScrollBar>
#include <QScreen>
#include <QResizeEvent>
#include <QHeaderView>
#include <QKeySequenceEdit>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QStackedWidget>
#include <QScrollArea>
#include <QStyle>
#include <QTreeWidget>
#include <QToolTip>
#include <QVBoxLayout>

namespace {
// Keep the same controls and tab order when a row no longer fits.
class SettingsDialog final : public QDialog {
 public:
  using QDialog::QDialog;
  std::function<void(int)> arrange;
  void resizeEvent(QResizeEvent* event) override {
    if (arrange) arrange(event->size().width());
    QDialog::resizeEvent(event);
  }
};

class ShortcutSearch final : public QLineEdit {
  bool event(QEvent* event) override {
    if (event->type() == QEvent::ShortcutOverride || event->type() == QEvent::KeyPress) {
      auto* key = static_cast<QKeyEvent*>(event);
      const int k = key->key();
      // AltGr arrives as Ctrl+Alt and types a character.
      const bool typed = key->modifiers() == (Qt::ControlModifier | Qt::AltModifier) &&
                         !key->text().isEmpty() && key->text().front().isPrint();
      if (k == Qt::Key_Return || k == Qt::Key_Enter ||
          ((k < Qt::Key_Shift || k > Qt::Key_ScrollLock) && !typed &&
           (key->modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier) ||
            (k >= Qt::Key_F2 && k <= Qt::Key_F35)))) {
        if (event->type() == QEvent::KeyPress && k != Qt::Key_Return && k != Qt::Key_Enter)
          setText(QKeySequence(key->keyCombination()).toString(QKeySequence::NativeText));
        key->accept();
        return true;
      }
    }
    return QLineEdit::event(event);
  }
};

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
    sections->addWidget(new QLabel(tr("A new language is used after you restart the program."), this));
    rules::addSection(sections, tr("Panels"));
    auto* layoutGroup = new QWidget(this);
    layoutGroup->setObjectName("dockLayout");
    layoutGroup->setEnabled(editable);
    auto* layout = new QVBoxLayout(layoutGroup);
    rules::applySpacing(layout, 0);
    navigation = new QCheckBox(tr("Navigation"), layoutGroup);
    navigation->setChecked(config.data.navigation_to_bottom);
    layout->addWidget(navigation);
    panels = new QCheckBox(tr("Side panels"), layoutGroup);
    panels->setChecked(config.data.side_panels_to_bottom);
    layout->addWidget(panels);
    auto* panelsForm = new QFormLayout;
    panelsForm->addRow(tr("Use the full height for"), layoutGroup);
    sections->addLayout(panelsForm);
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
    auto* controls = new QVBoxLayout(this);
    rules::applySpacing(controls);
    cards = new QGridLayout;
    controls->addLayout(cards);
    cards->setColumnStretch(0, 1);
    auto* group = new QWidget;
    group->setObjectName("thumbnailSizes");
    cards->addWidget(group, 0, 0);
    auto* top = new QVBoxLayout(group);
    rules::applySpacing(top, 0);
    rules::addSection(top, tr("Cards"));
    auto sizes = [&](QVBoxLayout* parent, QBoxLayout*& line) {
      line = new QBoxLayout(QBoxLayout::LeftToRight);
      parent->addLayout(line);
      line->addWidget(new QLabel(tr("Small, medium, large")), 1);
      auto* fieldsRow = new QHBoxLayout;
      line->addLayout(fieldsRow);
      return fieldsRow;
    };
    auto* form = sizes(top, thumbnails);
    const QStringList names{tr("&Small"), tr("&Medium"), tr("&Large")};
    for (int i = 0; i < 3; ++i) {
      auto* spin = boxes[i] = new QSpinBox(group);
      spin->setRange(app::min_thumbnail, app::max_thumbnail);
      spin->setValue(config.thumbnail_sizes[i]);
      spin->setAccessibleName(tr("Card size: %1").arg(QString(names[i]).remove('&')));
      form->addWidget(spin);
      connect(spin, &QSpinBox::valueChanged, this, [this, i] {
        selected = i;
        updatePreview();
      });
    }
    error = new QLabel(tr("Use increasing sizes."), group);
    form->addWidget(new QLabel(tr("px")));
    top->addWidget(error);
    auto* options = new QWidget;
    top->addWidget(options);
    grid = new QGridLayout(options);
    rules::applySpacing(grid, 0);
    const auto check = [&](int n, QString text, bool app::CardFields::*field) {
      auto* box = new QCheckBox(text, options);
      box->setChecked(fields.*field);
      checks[n] = box;
      grid->addWidget(box, 0, n, Qt::AlignLeft);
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
    cardTips = check(4, tr("Tooltips"), &app::CardFields::tooltips);
    cardTips->setObjectName("cardTooltips");
    explanation = new QLabel(tr("Enable Show tooltips in Appearance to use card tooltips."), options);
    explanation->setWordWrap(true);
    top->addWidget(explanation);
    cards->setRowStretch(2, 1);
    auto* rows = new QWidget;
    rows->setObjectName("rowHeights");
    cards->addWidget(rows, 2, 0);
    auto* rowSection = new QVBoxLayout(rows);
    rules::applySpacing(rowSection, 0);
    rowSection->addSpacing(0);
    rules::addSection(rowSection, tr("Table rows"));
    auto* table = sizes(rowSection, heightsLine);
    const auto labels = Catalog::heightLabels();
    heightBox = new QComboBox(rows);
    for (int i = 0; i < 3; ++i) {
      auto* spin = rowBoxes[i] = new QSpinBox(rows);
      spin->setRange(app::min_row_height, app::max_thumbnail);
      spin->setValue(config.table_row_heights[i]);
      spin->setAccessibleName(tr("Row height: %1").arg(labels[i]));
      table->addWidget(spin);
      heightBox->addItem(labels[i]);
      connect(spin, &QSpinBox::valueChanged, this, &CatalogPage::updateHeights);
    }
    rowError = new QLabel(tr("Use increasing heights from %1 to %2 px.")
                               .arg(app::min_row_height).arg(app::max_thumbnail), rows);
    rowError->setWordWrap(true);
    table->addWidget(new QLabel(tr("px")));
    rowSection->addWidget(rowError);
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
    auto* use = new QHBoxLayout;
    use->addWidget(new QLabel(tr("Use now")));
    use->addStretch();
    heightBox->setAccessibleName(tr("Use now"));
    use->addWidget(heightBox);
    rowSection->addLayout(use);
    rowSection->addStretch();
    sample = new QLabel;
    sample->setObjectName("sampleCard");
    sample->installEventFilter(this);
    sample->setAlignment(Qt::AlignCenter);
    sample->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    const auto size = Catalog::sampleCard(*this, app::default_thumbnail_sizes[1], fields, tags)
                          .deviceIndependentSize().toSize();
    sample->setFixedSize(size);
    cards->addWidget(sample, 0, 1, 3, 1, Qt::AlignTop);
    rules::addSection(controls, tr("Preview"));
    controls->addWidget(previewSettings = new QWidget);
    previewSettings->setObjectName("settingsPreview");
    auto* reset = new QPushButton(tr("Restore Default Sizes"));
    reset->setObjectName("restoreSizes");
    reset->setToolTip(tr("Restore the default card sizes and table row heights."));
    controls->addWidget(reset, 0, Qt::AlignLeft);
    rules::addSection(controls, tr("Sensitive assets"));
    controls->addWidget(sensitive = new QWidget);
    sensitive->setObjectName("sensitiveAssets");
    controls->addStretch();
    connect(reset, &QPushButton::clicked, this, [this] {
      for (int i = 0; i < 3; ++i) {
        boxes[i]->setValue(app::default_thumbnail_sizes[i]);
        rowBoxes[i]->setValue(app::table_heights[i]);
      }
      selected = 1;
      updatePreview();
    });
    updatePreview();
    setEnabled(editable);
  }

  app::ThumbnailSizes values() const { return {boxes[0]->value(), boxes[1]->value(), boxes[2]->value()}; }
  app::RowHeights heights() const { return {rowBoxes[0]->value(), rowBoxes[1]->value(), rowBoxes[2]->value()}; }
  int rowHeight() const { return heightBox->currentData().toInt(); }
  QWidget *previewSettings, *sensitive;
  void arrange(int width) {
    int wide = 0;
    for (auto* check : checks) wide += check->sizeHint().width() + rules::gap;
    const bool side = width >= wide + sample->width() + rules::gap;
    cards->removeWidget(sample);
    if (side) cards->addWidget(sample, 0, 1, 3, 1, Qt::AlignTop);
    else cards->addWidget(sample, 1, 0, Qt::AlignLeft);
    const int space = side ? width - sample->width() - rules::gap : width;
    const int columns = space >= wide ? 5 : 2;
    for (int i = 0; i < 5; ++i) grid->addWidget(checks[i], i / columns, i % columns, Qt::AlignLeft);
    for (auto* line : {thumbnails, heightsLine}) {
      const int need = line->itemAt(0)->sizeHint().width() + rules::gap + line->itemAt(1)->sizeHint().width();
      line->setDirection(space < need ?
                         QBoxLayout::TopToBottom : QBoxLayout::LeftToRight);
    }
  }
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
  QGridLayout* cards;
  QBoxLayout *thumbnails, *heightsLine;
  QGridLayout* grid;
  QCheckBox* checks[5]{};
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
    search = new ShortcutSearch;
    search->setObjectName("commandSearch");
    search->setPlaceholderText(tr("Find a command or shortcut"));
    search->setAccessibleName(search->placeholderText());
    layout->addWidget(search);
    tree = new QTreeWidget(this);
    tree->setAccessibleName(tr("Command"));
    tree->setRootIsDecorated(false);
    tree->setHeaderLabels({tr("Command"), tr("Shortcut"), QString()});
    tree->headerItem()->setData(2, Qt::AccessibleTextRole, tr("Status"));
    tree->header()->setStretchLastSection(false);
    tree->header()->setSectionResizeMode(QHeaderView::Stretch);
    tree->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    tree->setWordWrap(true);
    empty = rules::emptyHint(tree->viewport(), tr("No matching commands"));
    layout->addWidget(tree);
    editor = new QKeySequenceEdit(this);
    editor->setAccessibleName(tr("Shortcut"));
    if (auto* line = editor->findChild<QLineEdit*>()) line->setAccessibleName(editor->accessibleName());
    auto* row = new QHBoxLayout;
    row->addWidget(new QLabel(tr("Shortcut")));
    assign = new QPushButton(tr("Assign"), this);
    reset = new QPushButton(tr("Reset"), this);
    canEdit = editable;
    row->addWidget(editor, 1);
    auto* actions = new QHBoxLayout;
    actions->addWidget(assign);
    actions->addWidget(reset);
    editRow = new QBoxLayout(QBoxLayout::LeftToRight);
    editRow->addLayout(row, 1);
    editRow->addLayout(actions);
    layout->addLayout(editRow);
    editor->setEnabled(editable);
    assign->setEnabled(editable);
    reset->setEnabled(editable);
    if (!config.canSave(File::keybindings))
      layout->addWidget(new QLabel(tr("Keyboard shortcuts are read-only."), this));
    for (const auto* command : menuOrder(commands.all(), table)) {
      auto* item = new QTreeWidgetItem(tree, {commandPath(*command, table)});
      item->setIcon(0, icons::aligned(icons::command(command->id)));
      item->setData(0, Qt::UserRole, QString::fromStdString(command->id));
    }
    connect(tree, &QTreeWidget::currentItemChanged, this, [this] {
      if (auto* current = tree->currentItem()) editor->setKeySequence(QKeySequence(current->text(1)));
    });
    connect(search, &QLineEdit::textChanged, this, &KeyboardPage::filter);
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
    refreshKeys();
  }
  void arrange(int width) {
    editRow->setDirection(width < editRow->itemAt(0)->sizeHint().width() +
        editRow->itemAt(1)->sizeHint().width() + rules::gap ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight);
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
      const auto shortcut = key.assigned.toString(QKeySequence::NativeText);
      item->setText(1, shortcut);
      QStringList others;
      if (!key.assigned.isEmpty()) {
        for (int j = 0; j < tree->topLevelItemCount(); ++j) {
          auto* peer = tree->topLevelItem(j);
          if (peer == item) continue;
          const auto& other = bindings.at(id(peer));
          if (other.assigned != key.assigned) continue;
          const auto name = peer->text(0).section(" / ", -1);
          if (!other.effective.isEmpty()) others.prepend(name);
          else others.append(name);
        }
      }
      auto status = key.custom ? tr("Changed") : QString();
      if (!others.isEmpty()) {
        auto name = others.first();
        if (others.size() > 1) name = tr("%1 and %2 more").arg(name).arg(others.size() - 1);
        status = (key.conflict ? tr("Not active. Used by %1") : tr("Also used by %1")).arg(name);
      }
      item->setText(2, status);
      item->setIcon(2, key.conflict ? icons::get(icons::Name::TriangleAlert) : QIcon());
      item->setToolTip(0, item->text(0));
      item->setToolTip(1, shortcut);
      item->setToolTip(2, others.isEmpty() ? status : others.join("\n"));
    }
    filter();
  }
  void filter() {
    const auto query = search->text().trimmed();
    QTreeWidgetItem* first = nullptr;
    for (int i = 0; i < tree->topLevelItemCount(); ++i) {
      auto* item = tree->topLevelItem(i);
      const bool match = item->text(0).contains(query, Qt::CaseInsensitive) ||
                         item->text(1).contains(query, Qt::CaseInsensitive);
      item->setHidden(!match);
      if (match && !first) first = item;
    }
    if (!tree->currentItem() || tree->currentItem()->isHidden()) tree->setCurrentItem(first);
    empty->setVisible(!first);
    for (auto* w : {assign, reset}) w->setEnabled(canEdit && first);
    editor->setEnabled(canEdit && first);
    editor->setKeySequence(first ? QKeySequence(tree->currentItem()->text(1)) : QKeySequence());
  }
  QLineEdit* search;
  QLabel* empty;
  QPushButton *assign, *reset;
  bool canEdit;
  QBoxLayout* editRow;
  const am::automation::CommandRegistry& commands;
  QTreeWidget* tree;
  QKeySequenceEdit* editor;
};
}  // namespace

void MainWindow::settingsDialog(bool keyboard, bool previewPage) {
  SettingsDialog dialog(this);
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
    auto* area = new QScrollArea;
    area->setFrameShape(QFrame::NoFrame);
    area->setAccessibleName(page->windowTitle());
    area->setWidgetResizable(true);
    area->setWidget(page);
    pages->addWidget(area);
    return pages->indexOf(area);
  };
  const bool appearanceEditable = available("theme.system");
  const bool keysEditable = !options.safe && config.canSave(File::keybindings);
  const QList<QAction*> themes{actions.at("theme.system"), actions.at("theme.light"), actions.at("theme.dark")};
  auto* appearance = new AppearancePage(config, appearanceEditable, options.safe, themes);
  auto* catalogPage = new CatalogPage(*catalog, config.data, appearanceEditable);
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
  form->setContentsMargins(0, 0, 0, 0);
  auto* background = new QComboBox;
  background->addItem(tr("Theme"), "theme");
  background->addItem(tr("Dark"), "dark");
  background->addItem(tr("Light"), "light");
  background->addItem(tr("Checkerboard"), "checkerboard");
  background->setCurrentIndex(background->findData(QString::fromStdString(current.preview_background)));
  form->addRow(tr("Background"), background);
  auto* fit = new QCheckBox(tr("Fit images to the panel"));
  fit->setChecked(current.preview_fit);
  form->addRow(fit);
  auto* section = catalogPage->sensitive;
  auto* sensitive = new QVBoxLayout(section);
  rules::applySpacing(sensitive, 0);
  auto* blur = new QCheckBox(tr("Blur pictures of assets with these tags"));
  blur->setObjectName("blurSensitive");
  blur->setChecked(config.data.blur_sensitive);
  sensitive->addWidget(blur);
  auto selectedTags = config.data.sensitive_tags;
  std::function<void()> updateTags;
  auto finishTags = rules::tagField(sensitive, drafts->choices, selectedTags, [&] { if (updateTags) updateTags(); });
  auto* tagEdit = section->findChild<QLineEdit*>("tagInput");
  auto* noTags = new QLabel(tr("No tags selected. No pictures will be blurred."));
  noTags->setObjectName("noSensitiveTags");
  sensitive->addWidget(noTags);
  auto* shortcuts = new KeyboardPage(config, keysEditable, catalog->isTable(), commands);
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
  days->setRange(1, std::numeric_limits<int>::max());
  auto* duration = new QComboBox;
  duration->setObjectName("jobRetention");
  duration->addItems({tr("For"), tr("Always")});
  duration->setEnabled(appearanceEditable);
  duration->setCurrentIndex(config.data.job_history_days ? 0 : 1);
  days->setValue(config.data.job_history_days ? config.data.job_history_days : app::UserConfig{}.job_history_days);
  days->setEnabled(appearanceEditable);
  auto* length = new QHBoxLayout;
  length->addWidget(duration);
  length->addWidget(days);
  length->addStretch();
  auto updateDays = [=] {
    days->setVisible(!duration->currentIndex());
    days->setSuffix(days->value() == 1 ? tr(" day") : tr(" days"));
  };
  updateDays();
  connect(duration, &QComboBox::currentIndexChanged, days, updateDays);
  connect(days, &QSpinBox::valueChanged, days, updateDays);
  auto keepDays = [=] { return duration->currentIndex() ? 0 : days->value(); };
  duration->setAccessibleName(tr("Keep finished jobs"));
  history->addRow(tr("Keep finished jobs"), length);
  auto* retention = new QLabel(tr("Imports and failed jobs are never removed automatically."));
  retention->setWordWrap(true);
  history->addRow(retention);
  rules::addSection(sections, tr("Diagnostic log"));
  auto* logging = new QFormLayout;
  rules::applySpacing(logging, 0);
  sections->addLayout(logging);
  auto* enabled = new QCheckBox(tr("Write diagnostic log"));
  enabled->setObjectName("loggingEnabled");
  enabled->setChecked(config.data.logging_enabled);
  enabled->setEnabled(appearanceEditable && !options.noLog && options.logDir.isEmpty());
  logging->addRow(enabled);
  auto* detailed = new QCheckBox(tr("Include details for troubleshooting"));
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
  logging->addRow(folderRow);
  auto* open = new QPushButton(tr("Open Folder"));
  open->setEnabled(!logDirectory.isEmpty());
  connect(open, &QPushButton::clicked, this, [this] {
    if (!QDir(logDirectory).exists() || !QDesktopServices::openUrl(QUrl::fromLocalFile(logDirectory)))
      warn(tr("Cannot open the log folder."));
  });
  folderRow->addWidget(open);
  sections->addStretch();

  const bool programsEditable = !options.safe && config.canSave(File::applications);
  auto* applications = new programs::Page(this, programsEditable);
  auto* libraries = new QWidget;
  libraries->setWindowTitle(tr("Libraries"));
  auto* libraryLayout = new QVBoxLayout(libraries);
  rules::applySpacing(libraryLayout);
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
  auto* remove = button(tr("Disconnect…"), "disconnectLibrary");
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
      if (id == libraryId) {
        auto font = list->font();
        font.setBold(true);
        row->setFont(font);
      }
      if (id != libraryId && !connections->reason(ref.library_id).isEmpty())
        row->setIcon(icons::get(icons::Name::TriangleAlert));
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
  addPage(general, "settingsGeneral");
  addPage(appearance, "settingsAppearance");
  const int catalogIndex = addPage(catalogPage, "settingsCatalog");
  addPage(libraries, "settingsLibraries");
  addPage(applications, "settingsApplications");
  const int keyboardIndex = addPage(shortcuts, "settingsKeyboard");
  for (auto* layoutForm : pages->findChildren<QFormLayout*>())
    layoutForm->setFieldGrowthPolicy(QFormLayout::FieldsStayAtSizeHint);
  for (auto* control : pages->findChildren<QPushButton*>())
    control->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
  start->setMinimumContentsLength(int(tr("Last current library").size()));
  start->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
  const int navWidth = navigation->sizeHintForColumn(0) + 2 * navigation->fontMetrics().height();
  const int reserve = 2 * rules::margin + QScrollBar(Qt::Vertical).sizeHint().width();
  const auto wideRow = [](QBoxLayout* line) {
    int width = 0;
    for (int i = 0; i < line->count(); ++i)
      width += line->itemAt(i)->sizeHint().width() + rules::gap;
    return width;
  };
  const int libraryWidth = wideRow(controls);
  auto* programs = applications->findChild<QHBoxLayout*>("programControls");
  const int programWidth = programs ? wideRow(programs) : 0;
  const int threshold = reserve + navWidth + rules::margin +
      std::max({libraryWidth, programWidth, askTrash->sizeHint().width(), rules::formWidth});
  dialog.arrange = [=](int width) {
    const bool narrow = width < threshold;
    const int space = width - reserve - (narrow ? 0 : navWidth + rules::margin);
    body->setDirection(narrow ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight);
    navigation->setMinimumSize(0, 0);
    navigation->setMaximumSize(QWIDGETSIZE_MAX, QWIDGETSIZE_MAX);
    if (narrow) navigation->setFixedHeight(3 * navigation->sizeHintForRow(0) + 2 * navigation->frameWidth());
    else navigation->setFixedWidth(navWidth);
    controls->setDirection(space < libraryWidth ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight);
    if (programs) programs->setDirection(space < programWidth ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight);
    for (auto* formLayout : pages->findChildren<QFormLayout*>())
      formLayout->setRowWrapPolicy(narrow ? QFormLayout::WrapLongRows : QFormLayout::DontWrapRows);
    catalogPage->arrange(space);
    shortcuts->arrange(space);
  };
  dialog.arrange(qMin(rules::workWidth, screen()->availableGeometry().width()));
  navigation->setCurrentRow(previewPage ? catalogIndex :
                            keyboard ? keyboardIndex : lastSettingsPage);
  using Box = QDialogButtonBox;
  auto* buttons = new Box(Box::Ok | Box::Cancel | Box::Apply, &dialog);
  layout->addWidget(buttons);
  auto* apply = buttons->button(Box::Apply);
  const auto refreshButtons = [&] {
    noTags->setVisible(blur->isChecked() && selectedTags.empty());
    const bool valid = app::valid_sizes(catalogPage->values()) && app::valid_heights(catalogPage->heights());
    const bool dirty = appearanceEditable &&
        (blur->isChecked() != config.data.blur_sensitive || selectedTags != config.data.sensitive_tags ||
         !tagEdit->text().trimmed().isEmpty() || appearance->selectedTheme() != config.data.theme || timing->currentData().toString().toStdString() != config.data.write_changes ||
         start->currentData().toString().toStdString() != config.data.startup_library ||
         keepDays() != config.data.job_history_days ||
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
      finishTags();
      config.data.sensitive_tags = selectedTags;
      config.data.blur_sensitive = blur->isChecked();
      catalog->applySensitive();
      config.data.startup_library = start->currentData().toString().toStdString();
      config.data.job_history_days = keepDays();
      jobsWindow->retentionChanged(keepDays());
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
        statusBar()->showMessage(AppearancePage::restartHint(), rules::instructionMs);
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
  updateTags = refreshButtons;
  connect(tagEdit, &QLineEdit::textChanged, buttons, refreshButtons);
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
  for (auto* control : dialog.findChildren<QPushButton*>()) control->setAutoDefault(false);
  for (auto* label : pages->findChildren<QLabel*>())
    if (!label->text().isEmpty() && !label->parentWidget()->inherits("QLineEdit")) label->setWordWrap(true);
  // A vertical scrollbar must leave the widest checkbox fully reachable.
  int minimumWidth = buttons->sizeHint().width();
  for (auto* check : pages->findChildren<QCheckBox*>())
    minimumWidth = qMax(minimumWidth, check->sizeHint().width());
  pages->setMinimumWidth(qMin(rules::formWidth, minimumWidth + QScrollBar(Qt::Vertical).sizeHint().width()));
  // Measure once, including inactive pages, after the responsive rows have
  // been arranged. Each page can scroll independently at a smaller size.
  dialog.ensurePolished();
  const auto available = dialog.screen()->availableGeometry().size();
  const int width = qMin(rules::workWidth, available.width());
  const int pageWidth = width - reserve - (width < threshold ? 0 : navWidth + rules::margin);
  int tallest = 0;
  for (int i = 0; i < pages->count(); ++i) {
    auto* page = static_cast<QScrollArea*>(pages->widget(i))->widget();
    const int height = page->hasHeightForWidth() ? page->heightForWidth(pageWidth) : page->sizeHint().height();
    tallest = qMax(tallest, qMax(height, page->minimumSizeHint().height()));
  }
  pages->setMinimumHeight(tallest);
  rules::sizeToContents(dialog, width);
  pages->setMinimumHeight(0);
  if (previewPage) background->setFocus();
  else navigation->setFocus();
  dialog.exec();
  lastSettingsPage = navigation->currentRow();
}

#include "settings.moc"
