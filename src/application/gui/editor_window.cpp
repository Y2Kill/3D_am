#include "inspector.hpp"

#include "catalog.hpp"
#include "draft_queue.hpp"
#include "window.hpp"

#include <QCloseEvent>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QShortcut>
#include <QVBoxLayout>

namespace {
QLabel* caption(const QString& text = {}) {
  auto* label = new QLabel;
  label->setTextFormat(Qt::PlainText);
  label->setText(text);
  label->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
  label->setWordWrap(true);
  return label;
}

// The minimum height of wrapped labels assumes the narrowest width. The scroll
// area would then stretch the form and leave gaps between its fields. Without
// that minimum it asks for the height at the actual width.
class Page final : public QWidget {
  QSize minimumSizeHint() const override { return {QWidget::minimumSizeHint().width(), 0}; }
};

void retire(QWidget* widget) {
  widget->hide();
  widget->setParent(nullptr);
  widget->deleteLater();
}
}  // namespace

// The editor is a second view of Inspector's selected asset. Only controls
// that have not yet submitted their input own temporary values.
struct Inspector::EditorWindow final : QWidget {
  Inspector* source;
  QLabel *title, *cover, *summary, *reason, *count, *problem;
  QPushButton *previous, *next, *write, *discard, *error;
  QWidget *warning, *body;
  QListWidget* sections;
  QScrollArea* scroll;
  QVBoxLayout* form;
  QMap<QString, QVBoxLayout*> groups;
  QMap<QString, QWidget*> slotsByKey;
  QMap<QString, Detail> shown;
  QString asset;
  bool waiting = false;
  explicit EditorWindow(Inspector* inspector) : QWidget(inspector->window, Qt::Window), source(inspector) {
    setObjectName("detailsWindow");
    setWindowTitle(Inspector::tr("Edit details"));
    setMinimumSize(640, 480);
    resize(900, 700);
    auto* layout = new QVBoxLayout(this);
    auto* header = new QHBoxLayout;
    layout->addLayout(header);
    cover = caption();
    cover->setAccessibleName(Inspector::tr("Cover"));
    cover->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    cover->setFixedSize(60, 60);
    cover->setAlignment(Qt::AlignCenter);
    header->addWidget(cover);
    auto* info = new QVBoxLayout;
    header->addLayout(info, 1);
    title = caption();
    title->setObjectName("editorTitle");
    auto font = title->font();
    font.setBold(true);
    title->setFont(font);
    title->setWordWrap(false);
    info->addWidget(title);
    summary = caption();
    info->addWidget(summary);
    auto button = [](QBoxLayout* box, QString text, QString name, auto fn) {
      auto* b = new QPushButton(text);
      b->setObjectName(name);
      connect(b, &QPushButton::clicked, b, fn);
      box->addWidget(b);
      return b;
    };
    previous = button(header, Inspector::tr("Previous"), "previousAsset", [this] { moveAsset(-1); });
    next = button(header, Inspector::tr("Next"), "nextAsset", [this] { moveAsset(1); });
    connect(source->catalog->model, &AssetListModel::inserted, this, [this](int) {
      if (waiting) moveAsset(1);
    });
    connect(source->catalog->model, &AssetListModel::coverReady, this, [this](int index) {
      if (index == source->row) showCover();
    });
    connect(source->catalog->model, &AssetListModel::failed, this, [this] { waiting = false; });
    warning = new QWidget;
    warning->setObjectName("editorConflict");
    auto* actions = new QHBoxLayout(warning);
    problem = caption();
    problem->setMaximumHeight(problem->fontMetrics().height() * 4);
    actions->addWidget(problem, 1);
    button(actions, Inspector::tr("Retry"), "editorRetry", [this] {
      if (source->flushInputs()) source->window->drafts->retry(asset);
    });
    button(actions, Inspector::tr("Discard"), "discardConflict", [this] { discardAsset(); });
    layout->addWidget(warning);
    reason = caption();
    reason->setObjectName("editorReason");
    layout->addWidget(reason);
    body = new QWidget;
    auto* split = new QHBoxLayout(body);
    split->setContentsMargins(0, 0, 0, 0);
    sections = new QListWidget;
    sections->setObjectName("editorSections");
    sections->setAccessibleName(Inspector::tr("Sections"));
    sections->setWordWrap(true);
    split->addWidget(sections);
    scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setMinimumWidth(0);
    split->addWidget(scroll, 1);
    layout->addWidget(body, 1);
    const QList<QPair<QString, QString>> labels{
        {"title", Inspector::tr("Title")}, {"classification", Inspector::tr("Tags and categories")},
        {"suggestions", Inspector::tr("Suggestions")}, {"description", Inspector::tr("Description")},
        {"authors", Inspector::tr("Authors and license")}, {"links", Inspector::tr("Links and dates")},
        {"fields", Inspector::tr("Custom fields")}};
    auto* page = new Page;
    form = new QVBoxLayout(page);
    for (const auto& [id, name] : labels) {
      auto* item = new QListWidgetItem(name, sections);
      item->setData(Qt::UserRole, id);
      auto* group = new QWidget;
      group->setObjectName("editorSection-" + id);
      group->setAccessibleName(name);
      group->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Minimum);
      auto* box = new QVBoxLayout(group);
      box->setContentsMargins(8, 8, 8, 8);
      auto* sectionTitle = caption(name);
      sectionTitle->setFont(font);
      sectionTitle->setBackgroundRole(QPalette::AlternateBase);
      sectionTitle->setAutoFillBackground(true);
      sectionTitle->setMargin(5);
      box->addWidget(sectionTitle);
      form->addWidget(group);
      groups.insert(id, box);
    }
    sections->setFixedWidth(sections->sizeHintForColumn(0) + fontMetrics().height() * 2);
    form->addStretch();
    scroll->setWidget(page);
    auto jump = [this](QListWidgetItem* item) {
      if (!item) return;
      const auto key = item->data(Qt::UserRole).toString();
      scroll->verticalScrollBar()->setValue(groups.value(key)->parentWidget()->y());
    };
    connect(sections, &QListWidget::currentItemChanged, this, jump);
    connect(sections, &QListWidget::itemClicked, this, jump);
    error = new QPushButton;
    error->setFlat(true);
    error->setObjectName("fieldError");
    error->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    connect(error, &QPushButton::clicked, this, [this] { focusField(error->property("field").toString()); });
    layout->addWidget(error);
    auto* footer = new QHBoxLayout;
    layout->addLayout(footer);
    count = caption();
    count->setObjectName("editorCount");
    footer->addWidget(count, 1);
    auto save = [this] { if (write->isEnabled()) source->window->drafts->writeAll(); };
    write = button(footer, Inspector::tr("Write changes"), "editorWrite", save);
    new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_S), this, save);
    discard = button(footer, Inspector::tr("Discard"), "editorDiscard", [this] { discardAsset(); });
    button(footer, Inspector::tr("Close"), "editorClose", [this] { close(); });
  }

  void closeEvent(QCloseEvent* event) override {
    if (!source->window->closed && !source->flushInputs()) { event->ignore(); return; }
    source->saveGeometry();
    clear();
    QWidget::closeEvent(event);
  }

  void moveAsset(int delta) {
    auto* c = source->catalog;
    waiting = false;
    if (asset.isEmpty() || source->row < 0 || !source->flushInputs()) return;
    const int index = source->row + delta;
    if (index == c->model->rowCount() && c->model->more()) {
      waiting = true;
      c->model->fetch();
    } else if (index >= 0 && index < c->model->rowCount()) {
      c->selection->setCurrentIndex(c->model->index(index, 0),
                                    QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
      c->view()->scrollTo(c->selection->currentIndex());
    }
  }
  void showCover() {
    if (source->row < 0 || source->row >= source->catalog->model->rowCount()) return;
    const auto* image = source->catalog->model->cover(source->row);
    if (image && !image->image.isNull())
      cover->setPixmap(QPixmap::fromImage(image->image.scaled(cover->size(), Qt::KeepAspectRatio, Qt::SmoothTransformation)));
    else cover->setText(QStringLiteral("◇"));
  }
  void clear() {
    waiting = false;
    asset.clear();
    source->windowInputs.clear();
    slotsByKey.clear();
    shown.clear();
    for (auto* box : groups)
      while (box->count() > 1) {
        auto* item = box->takeAt(1);
        retire(item->widget());
        delete item;
      }
    sections->setCurrentRow(0);
    scroll->verticalScrollBar()->setValue(0);
  }
  void discardAsset() {
    const auto id = asset;
    clear();
    source->window->drafts->discard(id);
    source->refreshDraft();
  }
  void focusField(const QString& key) {
    if (auto* control = source->windowInputs.value(key)) control->focus();
    else if (auto* slot = slotsByKey.value(key)) {
      scroll->ensureWidgetVisible(slot);
      if (auto* b = slot->findChild<QPushButton*>("addValue-" + key)) b->click();
    }
  }
  void status() {
    const auto* queue = source->window->drafts;
    const auto changes = queue->changeCount(asset);
    count->setText(Inspector::tr("%1 unwritten changes").arg(changes));
    write->setEnabled(!asset.isEmpty() && source->canEdit() && !source->storageReadOnly && queue->canWrite());
    discard->setEnabled(!asset.isEmpty() && ((changes && queue->canDiscard()) || (!changes && source->hasInput())));
    error->hide();
    for (auto* field : source->windowInputs) {
      if (field->error->isHidden()) continue;
      error->setProperty("field", field->field);
      error->setText(shown.value(field->field).title + " · " + field->error->text());
      error->show();
      break;
    }
  }

  void displayField(const Detail& entry, bool adding = false) {
    const auto k = entry.key;
    const auto id = entry.section.isEmpty() ? (k == "title" ? "title" : "classification") :
                    entry.section == "properties" ? "links" : entry.section;
    auto* box = groups.value(id);
    auto* slot = slotsByKey.value(k);
    if (!slot) {
      slot = new QWidget;
      slot->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Minimum);
      auto* column = new QVBoxLayout(slot);
      column->setContentsMargins(0, 0, 0, 0);
      box->addWidget(slot);
      slotsByKey.insert(k, slot);
    }
    auto* layout = static_cast<QVBoxLayout*>(slot->layout());
    source->windowInputs.remove(k);
    while (auto* item = layout->takeAt(0)) {
      retire(item->widget());
      delete item;
    }
    shown.insert(k, entry);
    const bool list = k == "tags" || k == "categories" || k == "authors" || k == "links";
    if (!entry.supported()) {
      layout->addWidget(caption(Inspector::tr("%1 · Read only").arg(entry.title)));
      layout->addWidget(caption(source->formatted(entry)));
      return;
    }
    if (!adding && !list && entry.missing()) {
      auto* placeholder = new QWidget;
      auto* line = new QHBoxLayout(placeholder);
      line->setContentsMargins(0, 0, 0, 0);
      auto text = Inspector::tr("%1 · Not set").arg(entry.title);
      if (entry.changed()) text += Inspector::tr(" · Not written");
      line->addWidget(caption(text), 1);
      auto* add = new QPushButton(Inspector::tr("+"));
      add->setAccessibleName(Inspector::tr("Add %1").arg(entry.title));
      add->setObjectName("addValue-" + k);
      line->addWidget(add);
      connect(add, &QPushButton::clicked, this, [this, entry] {
        displayField(entry, true);
        focusField(entry.key);
      });
      layout->addWidget(placeholder);
      if (entry.changed()) {
        auto* undo = new QPushButton(Inspector::tr("Undo"));
        undo->setObjectName("undo-" + k);
        connect(undo, &QPushButton::clicked, this, [this, entry] { source->applyValue(entry, entry.original); });
        line->addWidget(undo);
      }
      return;
    }
    auto* field = source->fieldEditor(layout, entry, false);
    source->windowInputs.insert(k, field);
    field->show();
    field->cancel = [this, k] {
      for (const auto& current : source->details(source->window->drafts->overlay(source->data)))
        if (current.key == k) {
          displayField(current);
          if (auto* add = slotsByKey.value(k)->findChild<QPushButton*>("addValue-" + k)) add->setFocus();
          else focusField(k);
          source->inputChanged();
          break;
        }
    };
  }

  void updateAsset(const Json& doc) {
    const bool valid = !doc.empty() && source->row >= 0;
    const auto id = valid ? source->editedAsset() : QString();
    if (asset != id) clear();
    asset = id;
    body->setVisible(valid);
    warning->hide();
    previous->setEnabled(valid && source->row > 0);
    const auto* model = source->catalog->model;
    next->setEnabled(valid && (source->row + 1 < model->rowCount() || model->more()));
    if (!valid) {
      title->clear();
      summary->clear();
      cover->clear();
      reason->setText(source->catalog->selectionCount() == 1 ? Inspector::tr("Loading details…") :
                      Inspector::tr("Select one asset in the catalog to edit its details."));
      reason->show();
      status();
      return;
    }
    const auto& a = model->row(source->row);
    title->setText(source->heading->text());
    title->setToolTip(title->text().toHtmlEscaped());
    summary->setText(Inspector::tr("%1 files · %2").arg(QLocale().toString(a.files), a.sizeText()));
    showCover();
    reason->setText(source->editHint());
    reason->setVisible(!reason->text().isEmpty());
    if (source->storageReadOnly) {
      reason->setText(Inspector::tr("The library is read-only."));
      reason->show();
    }
    scroll->widget()->setEnabled(source->canEdit() && !source->storageReadOnly);
    if (a.edit == AssetRow::Failed) {
      const auto message = source->window->drafts->summary(asset, [this](const QString& key) { return source->originalName(key); });
      problem->setText(message);
      problem->setToolTip(message.toHtmlEscaped());
      warning->show();
    }
    const auto rows = source->details(doc);
    QSet<QString> live;
    // Dates follow links in this view.
    for (bool dates : {false, true}) for (const auto& entry : rows) {
      if ((entry.section == "properties") != dates) continue;
      const auto k = entry.key;
      live.insert(k);
      if (shown.contains(k)) {
        const auto before = shown.value(k);
        if (before.value == entry.value && before.original == entry.original && before.definition == entry.definition)
          continue;
        if (auto* field = source->windowInputs.value(k)) {
          if (field->pending()) continue;
          // Accept this control's own update in place. Rebuilding it would
          // lose the cursor or close an expanded category tree.
          if (before.definition == entry.definition && field->sync(entry.value, entry.original, entry.changed())) {
            shown.insert(k, entry);
            continue;
          }
        }
      }
      displayField(entry);
    }
    for (const auto& k : shown.keys())
      if (!live.contains(k)) {
        source->windowInputs.remove(k);
        shown.remove(k);
        retire(slotsByKey.take(k));
      }
    auto* suggestions = groups.value("suggestions");
    if (suggestions->count() > 1) retire(suggestions->itemAt(1)->widget());
    auto* cards = new QWidget;
    auto* layout = new QVBoxLayout(cards);
    source->suggestions(layout, doc);
    if (!layout->count()) layout->addWidget(caption(Inspector::tr("No suggestions")));
    suggestions->addWidget(cards);
    status();
  }
};

void Inspector::openEditor() {
  if (dockInput && !flushInputs()) return;
  if (editor && editor->isVisible()) {
    editor->raise();
    editor->activateWindow();
    return;
  }
  if (!editor) {
    editor = new EditorWindow(this);
    if (!window->options.safe) {
      const auto encoded = QByteArray::fromStdString(window->config.data.editor_geometry);
      auto geometry = QByteArray::fromBase64(encoded, QByteArray::AbortOnBase64DecodingErrors);
      if (!geometry.isEmpty() && !editor->restoreGeometry(geometry)) editor->resize(900, 700);
    }
  }
  editor->show();
  editor->raise();
  editor->activateWindow();
  if (data.empty() || row < 0) editor->updateAsset({});
  else refreshDraft();
}

bool Inspector::focusEditor(const QString& key) {
  if (!editor || !editor->isVisible()) return false;
  editor->raise();
  editor->activateWindow();
  editor->focusField(key);
  return true;
}

void Inspector::syncEditor(const Json& doc) {
  if (!editor || !editor->isVisible()) return;
  editor->updateAsset(doc);
  if (window->closed) editor->hide();
}
void Inspector::editorStatus() {
  if (editor && editor->isVisible()) editor->status();
}
void Inspector::saveEditorGeometry() {
  if (editor) window->config.data.editor_geometry = editor->saveGeometry().toBase64().toStdString();
}
