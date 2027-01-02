#include "inspector.hpp"
#include "window_rules.hpp"
#include <QToolButton>
#include "separate_window.hpp"

#include "catalog.hpp"
#include "draft_queue.hpp"
#include "window.hpp"

#include <QApplication>
#include <QCloseEvent>
#include <QLabel>
#include <QTextBoundaryFinder>
#include <QResizeEvent>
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

// Reflow in place so an active editor keeps its input, selection and focus.
class FieldRow final : public QWidget {
  QBoxLayout* row;
  QLabel* name;
  QWidget* content;
  void measure() {
    const int h = row->hasHeightForWidth() ? row->heightForWidth(width()) : row->sizeHint().height();
    if (minimumHeight() != h && h > 0) setMinimumHeight(h);
  }
  bool event(QEvent* e) override {
    const auto result = QWidget::event(e);
    if (e->type() == QEvent::LayoutRequest) measure();
    return result;
  }
  void resizeEvent(QResizeEvent* event) override {
    const int column = fontMetrics().horizontalAdvance(Inspector::tr("Tags and categories"));
    const int input = fontMetrics().horizontalAdvance(Inspector::tr("Search category paths")) +
                      fontMetrics().horizontalAdvance(Inspector::tr("More")) +
                      fontMetrics().horizontalAdvance(Inspector::tr("Confirm")) +
                      fontMetrics().horizontalAdvance(Inspector::tr("Dismiss"));
    const bool narrow = event->size().width() < column + input + row->spacing();
    row->setDirection(narrow ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight);
    const int widthAvailable = narrow ? event->size().width() : column;
    // Give long identifiers break opportunities without splitting a grapheme.
    const auto text = name->text();
    if (!text.contains(QChar(0x200b)) && fontMetrics().horizontalAdvance(text) > widthAvailable) {
      QTextBoundaryFinder breaks(QTextBoundaryFinder::Grapheme, text);
      QString wrapped;
      int previous = 0;
      for (auto at = breaks.toNextBoundary(); at >= 0; at = breaks.toNextBoundary()) {
        if (previous) wrapped += QChar(0x200b);
        wrapped += text.mid(previous, at - previous);
        previous = int(at);
      }
      name->setText(wrapped);
    }
    name->setFixedWidth(widthAvailable);
    name->setMinimumHeight(name->heightForWidth(widthAvailable));
    name->setAlignment(Qt::AlignTop | (narrow ? Qt::AlignLeft : Qt::AlignRight));
    row->invalidate();
    row->activate();
    measure();
    QWidget::resizeEvent(event);
  }
public:
  QVBoxLayout* fields;
  explicit FieldRow(const QString& title) {
    row = new QHBoxLayout(this);
    row->setContentsMargins(0, 0, 0, 0);
    name = new QLabel(title);
    name->setTextFormat(Qt::PlainText);
    name->setWordWrap(true);
    name->setFixedWidth(fontMetrics().horizontalAdvance(Inspector::tr("Tags and categories")));
    name->setObjectName("fieldCaption");
    name->setAccessibleName(title);
    row->addWidget(name, 0, Qt::AlignTop);
    content = new QWidget;
    content->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Minimum);
    fields = new QVBoxLayout(content);
    fields->setSizeConstraint(QLayout::SetNoConstraint);
    fields->setContentsMargins(0, 0, 0, 0);
    row->addWidget(content, 1);
    row->setSizeConstraint(QLayout::SetNoConstraint);
    setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Minimum);
  }
  QLabel* label() const { return name; }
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
  QToolButton *previous, *next;
  QLabel* position;
  QPushButton *write, *discard, *error;
  QWidget *warning, *body;
  QListWidget* sections;
  QScrollArea* scroll;
  QVBoxLayout* form;
  QMap<QString, QVBoxLayout*> groups;
  QMap<QString, QWidget*> slotsByKey;
  QMap<QString, Detail> shown;
  QString asset;
  bool waiting = false;
  QWidget* anchor = nullptr;
  void alignSection() {
    if (anchor) scroll->verticalScrollBar()->setValue(anchor->y());
  }
  bool eventFilter(QObject* watched, QEvent* event) override {
    if (watched == anchor && event->type() == QEvent::Move) alignSection();
    return QWidget::eventFilter(watched, event);
  }
  explicit EditorWindow(Inspector* inspector) : QWidget(inspector->window, Qt::Window), source(inspector) {
    setObjectName("detailsWindow");
    setWindowTitle(Inspector::tr("Edit Details"));
    resize(900, 700);
    auto* layout = new QVBoxLayout(this);
    rules::applySpacing(layout);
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
    auto arrow = [this, header](QString id, QString glyph, QString name, int step) {
      auto* key = new QToolButton;
      key->setObjectName(id);
      key->setText(glyph);
      key->setAccessibleName(name);
      key->setFocusPolicy(Qt::StrongFocus);
      header->addWidget(key);
      connect(key, &QToolButton::clicked, this, [this, step] { moveAsset(step); });
      return key;
    };
    previous = arrow("editorPrevious", "‹", Inspector::tr("Previous asset"), -1);
    position = new QLabel;
    position->setObjectName("editorPosition");
    header->addWidget(position);
    next = arrow("editorNext", "›", Inspector::tr("Next asset"), 1);
    connect(source->catalog->model, &AssetListModel::countChanged, this, [this] { updatePosition(); });
    connect(source->catalog->model, &AssetListModel::inserted, this, [this](int) {
      if (waiting) moveAsset(1);
      updatePosition();
    });
    connect(source->catalog->model, &AssetListModel::picturesChanged, this, [this] { showCover(); });
    connect(source->catalog->model, &AssetListModel::coverReady, this, [this](int index) {
      if (index == source->row) showCover();
    });
    connect(source->catalog->model, &AssetListModel::failed, this, [this] { waiting = false; updatePosition(); });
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
    scroll->setAccessibleName(windowTitle());
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    const int actionsWidth = QPushButton(Inspector::tr("Confirm")).sizeHint().width() +
                             QPushButton(Inspector::tr("Dismiss")).sizeHint().width() +
                             QPushButton(Inspector::tr("More")).sizeHint().width();
    scroll->setMinimumWidth(actionsWidth + 4 * fontMetrics().height());
    scroll->setMinimumHeight(3 * (fontMetrics().height() + previous->sizeHint().height() + layout->spacing()));
    split->addWidget(scroll, 1);
    layout->addWidget(body, 1);
    const QList<QPair<QString, QString>> labels{
        {"title", Inspector::tr("Title")}, {"classification", Inspector::tr("Tags and categories")},
        {"suggestions", Inspector::tr("Suggestions")}, {"description", Inspector::tr("Description")},
        {"authors", Inspector::tr("Authors and license")}, {"links", Inspector::tr("Links and dates")},
        {"sources", Inspector::tr("Sources")}, {"fields", Inspector::tr("Custom fields")}};
    auto* page = new QWidget;
    form = new QVBoxLayout(page);
    form->setSizeConstraint(QLayout::SetMinAndMaxSize);
    for (const auto& [id, name] : labels) {
      auto* item = new QListWidgetItem(name, sections);
      item->setData(Qt::UserRole, id);
      auto* group = new QWidget;
      group->setObjectName("editorSection-" + id);
      group->setAccessibleName(name);
      group->installEventFilter(this);
      group->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Minimum);
      auto* box = new QVBoxLayout(group);
      rules::applySpacing(box, rules::gap);
      if (!groups.isEmpty()) {
        form->addWidget(rules::divider());
      }
      form->addWidget(group);
      groups.insert(id, box);
    }
    sections->setFixedWidth(sections->sizeHintForColumn(0) + fontMetrics().height() * 2);
    form->addStretch();
    scroll->setWidget(page);
    // A reflow can move the section before the scroll range catches up.
    auto* bar = scroll->verticalScrollBar();
    connect(bar, &QScrollBar::rangeChanged, this, [this] { alignSection(); });
    connect(bar, &QScrollBar::actionTriggered, this, [this] { anchor = nullptr; });
    connect(bar, &QScrollBar::sliderPressed, this, [this] { anchor = nullptr; });
    connect(qApp, &QApplication::focusChanged, this, [this](QWidget*, QWidget* nextFocus) {
      if (nextFocus && scroll->isAncestorOf(nextFocus)) anchor = nullptr;
    });
    auto jump = [this](QListWidgetItem* item) {
      if (!item) return;
      const auto key = item->data(Qt::UserRole).toString();
      anchor = groups.value(key)->parentWidget();
      alignSection();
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
    auto policy = count->sizePolicy();
    policy.setRetainSizeWhenHidden(true);
    count->setSizePolicy(policy);
    footer->addWidget(count, 1);
    auto save = [this] { if (write->isEnabled()) source->window->drafts->writeAll(); };
    write = button(footer, Inspector::tr("Write Changes"), "editorWrite", save);
    write->setDefault(true);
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
    if (index == c->model->rowCount() && (c->model->more() || c->model->canRetryPage())) {
      waiting = true;
      updatePosition();
      if (c->model->canRetryPage()) c->model->retryPage();
      else c->model->fetch();
    } else if (index >= 0 && index < c->model->rowCount()) {
      c->selection->setCurrentIndex(c->model->index(index, 0),
                                    QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
      c->view()->scrollTo(c->selection->currentIndex());
    }
  }
  void showCover() {
    if (source->row < 0 || source->row >= source->catalog->model->rowCount()) { cover->clear(); return; }
    const auto* image = source->catalog->model->cover(source->row);
    if (image && !image->isModel() && !image->image.isNull()) {
      const bool hidden = source->catalog->model->pictureState(source->row) != PictureState::clear;
      const auto size = image->image.size().scaled(cover->size(), Qt::KeepAspectRatio);
      const auto raster = pictureForPaint(image->image, hidden, PicturePlace::editor);
      cover->setPixmap(QPixmap::fromImage(raster.scaled(size, Qt::IgnoreAspectRatio, Qt::SmoothTransformation)));
    } else cover->setText(QStringLiteral("◇"));
  }
  void clear() {
    waiting = false;
    asset.clear();
    source->windowInputs.clear();
    slotsByKey.clear();
    shown.clear();
    for (auto* box : groups)
      while (box->count() > 0) {
        auto* item = box->takeAt(0);
        retire(item->widget());
        delete item;
      }
    sections->setCurrentRow(0);
    anchor = nullptr;
    scroll->verticalScrollBar()->setValue(0);
  }
  size_t changesPending() const {
    size_t changes = source->window->drafts->changeCount(asset);
    for (auto* input : source->windowInputs)
      if (input->pending()) ++changes;
    return changes;
  }
  void discardAsset() {
    const auto id = asset;
    const auto n = changesPending();
    if (n > 1 && !rules::ask(this, "editorDiscardQuestion", Inspector::tr("Discard Changes"),
        Inspector::tr("Discard %1 unwritten changes to “%2”?").arg(n).arg(title->text()),
        Inspector::tr("This cannot be undone."), Inspector::tr("Discard"))) return;
    if (asset != id) return;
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
    const auto changes = changesPending();
    count->setVisible(changes > 0);
    count->setText(changes == 1 ? Inspector::tr("1 unwritten change") : Inspector::tr("%1 unwritten changes").arg(changes));
    write->setEnabled(!asset.isEmpty() && source->canEdit() && !source->storageReadOnly && queue->canWrite());
    discard->setEnabled(!asset.isEmpty() && ((changes && queue->canDiscard()) || (!queue->changeCount(asset) && source->hasInput())));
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
    auto* slot = static_cast<FieldRow*>(slotsByKey.value(k));
    if (!slot) {
      slot = new FieldRow(entry.title);
      box->addWidget(slot);
      slotsByKey.insert(k, slot);
    }
    slot->label()->setText(entry.title);
    auto* layout = slot->fields;
    source->windowInputs.remove(k);
    while (auto* item = layout->takeAt(0)) {
      retire(item->widget());
      delete item;
    }
    shown.insert(k, entry);
    const bool list = k == "tags" || k == "categories" || k == "authors" || k == "links" || k == "sources";
    if (!entry.supported()) {
      layout->addWidget(caption(Inspector::tr("Read only")));
      layout->addWidget(caption(source->formatted(entry)));
      return;
    }
    if (!adding && !list && entry.missing()) {
      auto* placeholder = new QWidget;
      auto* line = new QHBoxLayout(placeholder);
      line->setContentsMargins(0, 0, 0, 0);
      auto text = Inspector::tr("Not set");
      if (entry.changed()) text += Inspector::tr(" · Not written");
      auto* empty = caption(text);
      empty->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Preferred);
      line->addWidget(empty);
      auto* add = new QPushButton(Inspector::tr("+"));
      add->setAccessibleName(Inspector::tr("Add %1").arg(entry.title));
      add->setObjectName("addValue-" + k);
      add->setFixedWidth(add->sizeHint().height());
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
      line->addStretch();
      return;
    }
    auto* field = source->fieldEditor(layout, entry, false, slot->label());
    source->windowInputs.insert(k, field);
    field->show();
    field->cancel = [this, k] {
      for (const auto& current : source->details(source->window->drafts->overlay(source->data)))
        if (current.key == k) {
          const bool refocus = k != "sources" || (source->windowInputs.value(k) &&
              source->windowInputs.value(k)->isAncestorOf(QApplication::focusWidget()));
          displayField(current);
          if (!refocus) { source->inputChanged(); break; }
          if (auto* add = slotsByKey.value(k)->findChild<QPushButton*>("addValue-" + k)) add->setFocus();
          else focusField(k);
          source->inputChanged();
          break;
        }
    };
  }

  void updatePosition() {
    const bool valid = !asset.isEmpty() && source->row >= 0;
    previous->setEnabled(valid && source->row > 0);
    const auto* model = source->catalog->model;
    next->setEnabled(valid && !waiting && (source->row + 1 < model->rowCount() || model->more() || model->canRetryPage()));
    previous->setToolTip(previous->isEnabled() ? previous->accessibleName() : Inspector::tr("First asset"));
    next->setToolTip(next->isEnabled() ? next->accessibleName() : Inspector::tr("Last asset"));
    const auto total = model->total();
    const auto number = QLocale().toString(source->row + 1);
    position->setText(!valid ? QString() : total == -2 ? number : Inspector::tr("%1 of %2").arg(
        number, total == -1 ? QStringLiteral("…") : QLocale().toString(qlonglong(total))));
    position->setToolTip(total == -2 ? Inspector::tr("Count unavailable") : QString());
  }

  void updateAsset(const Json& doc) {
    const bool valid = !doc.empty() && source->row >= 0;
    const auto id = valid ? source->editedAsset() : QString();
    if (asset != id) clear();
    asset = id;
    body->setVisible(valid);
    warning->hide();
    updatePosition();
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
    const auto& a = source->catalog->model->row(source->row);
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
          if (field->sync && before.definition == entry.definition && field->sync(entry.value, entry.original, entry.changed())) {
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
    const auto proposals = doc.contains("suggestions") ? doc.at("suggestions").size() : 0;
    sections->item(2)->setText(proposals ? Inspector::tr("Suggestions  %1").arg(proposals) : Inspector::tr("Suggestions"));
    auto* suggestions = groups.value("suggestions");
    if (suggestions->count()) retire(suggestions->itemAt(0)->widget());
    auto* cards = new FieldRow(Inspector::tr("Suggestions"));
    auto* layout = cards->fields;
    source->suggestions(layout, doc, true);
    if (!layout->count()) layout->addWidget(caption(Inspector::tr("No suggestions")));
    suggestions->addWidget(cards);
    // Sections and dynamically replaced fields are not created in visual order.
    QWidget* previousControl = sections;
    for (auto* control : scroll->widget()->findChildren<QWidget*>()) {
      if (control->window() != this || !(control->focusPolicy() & Qt::TabFocus)) continue;
      QWidget::setTabOrder(previousControl, control);
      previousControl = control;
    }
    status();
  }
};

void Inspector::openEditor() {
  if (dockInput && !flushInputs()) return;
  if (editor && editor->isVisible()) {
    bringForward(editor);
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
  bringForward(editor);
  if (data.empty() || row < 0) editor->updateAsset({});
  else refreshDraft();
}

bool Inspector::focusEditor(const QString& key) {
  if (!editor || !editor->isVisible()) return false;
  bringForward(editor);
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
