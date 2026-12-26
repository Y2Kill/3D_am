#include "translations.hpp"
#include "inspector.hpp"

#include <QApplication>
#include <QClipboard>
#include <QComboBox>
#include <QDockWidget>
#include <QFontDatabase>
#include <QFormLayout>
#include <QHeaderView>
#include <QKeyEvent>
#include <QLabel>
#include <QListView>
#include <QMenu>
#include <QPainter>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QSplitter>
#include <QStackedWidget>
#include <QStyle>
#include <QTableView>
#include <QToolButton>
#include <QVBoxLayout>
#include <algorithm>
#include <climits>

#include "am/application/catalog_session.hpp"
#include "am/application/library_service.hpp"
#include "catalog.hpp"
#include "draft_queue.hpp"
#include "help.hpp"
#include "window.hpp"

namespace {
using J = nlohmann::json;
using Session = app::CatalogSession;
QString str(const J& v) {
  if (v.is_null()) return {};
  return QString::fromStdString(v.is_string() ? v.get<std::string>() : v.dump());
}
const J& field(const J& object, const char* name) {
  static const J empty;
  return object.contains(name) ? object.at(name) : empty;
}
QString get(const J& obj, const char* name) { return str(field(obj, name)); }
QString visibleName(const QString& raw) {
  QString result;
  result.reserve(raw.size());
  for (const auto ch : raw) {
    const auto code = ch.unicode();
    // Keep emoji joiners intact. Escape controls, line breaks and directional formatting.
    if (ch.category() == QChar::Other_Control || code == 0x061c || code == 0x200e || code == 0x200f ||
        (code >= 0x2028 && code <= 0x202e) || (code >= 0x2066 && code <= 0x206f))
      result += QStringLiteral("U+%1").arg(static_cast<int>(code), 4, 16, QLatin1Char('0')).toUpper();
    else
      result += ch;
  }
  return result;
}
QString pathTip(const J& file) {
  auto paths = visibleName(get(file, "original_path")).toHtmlEscaped();
  for (const auto& other : field(file, "other_paths"))
    paths += "<br>" + visibleName(str(other)).toHtmlEscaped();
  return "<qt><span style='white-space: pre-wrap'>" + paths + "</span></qt>";
}
QStringList values(const J& list) {
  QStringList result;
  for (auto& item : list) result << str(item);
  return result;
}
QLabel* plain(QString value = {}) {
  auto* l = new QLabel;
  l->setTextFormat(Qt::PlainText);
  l->setText(value);
  // Word wrap marks the policy as height-for-width, so it has to come last.
  l->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
  l->setWordWrap(true);
  return l;
}
void copyMenu(QWidget* widget, QString text) {
  widget->setContextMenuPolicy(Qt::CustomContextMenu);
  QObject::connect(widget, &QWidget::customContextMenuRequested, widget, [widget, text](QPoint p) {
    auto* menu = new QMenu(widget);
    menu->setAttribute(Qt::WA_DeleteOnClose);
    menu->addAction(Inspector::tr("Copy value"), [text] { QApplication::clipboard()->setText(text); });
    menu->popup(widget->mapToGlobal(p));
  });
}
QString why(const std::string& reason) {
  if (reason.empty()) return {};
  if (reason == "too_large") return Inspector::tr("Image exceeds the decoding limits");
  if (reason == "decode_failed") return Inspector::tr("Cannot decode the image");
  if (reason == "unsupported") return Inspector::tr("Unsupported image format");
  return Inspector::tr("No image");
}
QImage pixels(const app::Thumbnail& result) {
  const auto& p = result.pixels;
  if (p.rgba.empty()) return {};
  return QImage(reinterpret_cast<const uchar*>(p.rgba.data()), p.width, p.height, QImage::Format_RGBA8888).copy();
}
template <class T>
T take(am::Result<T> r) {
  if (!r) throw r.error();
  return std::move(*r);
}
// Only the main thread dereferences the guarded recipient. Tokens invalidate
// both queued work and completed results awaiting delivery.
template <class Task, class Done>
void background(Inspector* target, QString root, QString library, bool safe, std::stop_token token, Task task,
                Done done) {
  target->pool->start([guard = QPointer<Inspector>(target), before = target->beforeRead, limit = target->imageLimit,
                       root, library, safe, token, task, done]() mutable {
    if (token.stop_requested()) return;
    using Value = decltype(task(std::declval<Session&>()));
    auto post = [&](Value v, QString error = {}) {
      if (token.stop_requested()) return;
      QMetaObject::invokeMethod(
          qApp,
          [guard, token, done, v = std::move(v), error]() mutable {
            if (guard && !token.stop_requested()) done(std::move(v), error);
          },
          Qt::QueuedConnection);
    };
    try {
      app::CatalogOptions opts;
      if (before) before();
      if (limit) opts.limits.max_bytes = *limit;
      opts.disk_cache = !safe;
      auto session = take(Session::open(root.toStdU16String(), opts, token));
      if (session.library_id() != library.toStdString()) {
        post({}, Inspector::tr("Library changed"));
        return;
      }
      post(task(session));
    } catch (const am::Error& e) {
      if (e.code != am::Errc::cancelled && e.message_id != "am.cancelled")
        AM_LOG(warning, "gui", "asset.error", "Asset read failed", {}, &e);
      post({}, guiMessage(e));
    } catch (...) {
      post({}, Inspector::tr("Cannot read asset"));
    }
  });
}
QStringList states(const AssetRow& a) {
  QStringList list;
  if (a.health != "ok") list << AssetRow::healthLabel(a.health);
  if (a.incomplete) list << Inspector::tr("Incomplete");
  if (a.trashed) list << Inspector::tr("In Trash");
  if (a.suggestions) list << Inspector::tr("Has suggestions");
  return list;
}
class DockTitle final : public QWidget {
 public:
  DockTitle(QDockWidget* dock, QToolButton* options) : QWidget(dock) {
    auto* bar = new QHBoxLayout(this);
    bar->setContentsMargins(5, 1, 1, 1);
    bar->addWidget(new QLabel(dock->windowTitle()), 1);
    bar->addWidget(options);
    auto button = [&](QStyle::StandardPixmap icon, QString name) {
      auto* b = new QToolButton;
      b->setIcon(style()->standardIcon(icon));
      b->setToolTip(name);
      b->setAccessibleName(name);
      bar->addWidget(b);
      return b;
    };
    connect(button(QStyle::SP_TitleBarNormalButton, Inspector::tr("Float or dock")), &QToolButton::clicked, dock,
            [dock] { dock->setFloating(!dock->isFloating()); });
    connect(button(QStyle::SP_TitleBarCloseButton, Inspector::tr("Close")), &QToolButton::clicked, dock,
            &QWidget::close);
  }
};
}  // namespace
class Canvas final : public QWidget {
 public:
  QImage image;
  QString background = "theme";
  bool fit = true;
  std::function<void()> painted;
  explicit Canvas(QWidget* p) : QWidget(p) {
    setMinimumSize(32, 32);
    setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);
  }
  void paintEvent(QPaintEvent*) override {
    QPainter painter(this);
    painter.fillRect(rect(), background == "light"  ? QColor(Qt::white)
                             : background == "dark" ? QColor(32, 32, 32)
                                                    : palette().color(QPalette::Base));
    if (background == "checkerboard") {
      for (int y = 0; y < height(); y += 12)
        for (int x = 0; x < width(); x += 12)
          painter.fillRect(x, y, 12, 12, ((x + y) / 12) % 2 ? Qt::gray : Qt::lightGray);
    }
    if (image.isNull() && !property("empty").toBool()) {
      style()
          ->standardIcon(QStyle::SP_FileIcon)
          .paint(&painter, rect().center().x() - 16, rect().center().y() - 16, 32, 32);
    } else {
      if (image.isNull()) return;
      const auto scaled = fit ? image.size().scaled(size(), Qt::KeepAspectRatio) : image.size() / devicePixelRatioF();
      QRect to(QPoint(), scaled);
      to.moveCenter(rect().center());
      painter.setRenderHint(QPainter::SmoothPixmapTransform, fit);
      painter.drawImage(to, image);
    }
    if (painted) {
      auto f = std::move(painted);
      painted = {};
      f();
    }
  }
};

Inspector::Inspector(Catalog* c, MainWindow* w, QDockWidget* dock, QDockWidget* list, QDockWidget* details)
    : QObject(c), catalog(c), window(w) {
  pool = new QThreadPool(c);
  // Hypothesis: one foreground read and at most two neighboring assets.
  pool->setMaxThreadCount(3);
  setup(w);
  connect(w, &MainWindow::libraryReady, this, [this] {
    storageReadOnly = false;
    if (window->options.safe) return;
    // A writer lock is transient and must not disable editing. A read-only
    // volume cannot accept the eventual write even after the lock clears.
    window->libraryWorker.start([this, epoch = window->generation, path = catalog->root.toStdU16String()] {
      auto info = app::inspect_library(path);
      if (!info) return;
      const auto reason = info->value.value("write_unavailable_reason", "");
      QMetaObject::invokeMethod(this, [this, epoch, reason] {
        if (window->closed || epoch != window->generation) return;
        storageReadOnly = reason == "storage_read_only" || reason == "not_writable";
        if (storageReadOnly && !data.empty()) refreshDraft();
      });
    });
  });
  const auto panel = [this](QDockWidget* host, QWidget* body, const QString& hint) {
    auto* pages = new QStackedWidget(host);
    auto* empty = new QWidget(pages);
    if (body == preview) {
      empty->setContextMenuPolicy(Qt::CustomContextMenu);
      connect(empty, &QWidget::customContextMenuRequested, this, [this, empty](QPoint p) { menu(empty, p, false); });
    }
    auto* box = new QVBoxLayout(empty);
    box->setContentsMargins(2, 2, 2, 2);
    box->setSpacing(0);
    box->addStretch();
    auto* label = plain(hint);
    label->setAlignment(Qt::AlignCenter);
    box->addWidget(label);
    auto* help = new QPushButton(tr("Press F1 for help."), empty);
    help->setObjectName("panelHelp");
    help->setFlat(true);
    auto font = help->font();
    font.setUnderline(true);
    help->setFont(font);
    connect(help, &QPushButton::clicked, this, [this, host] { window->showHelp(helpTopic(host)); });
    box->addWidget(help, 0, Qt::AlignHCenter);
    box->addStretch();
    connect(pages, &QStackedWidget::currentChanged, host, [host, hint, help](int index) {
      host->setAccessibleDescription(index == 0 ? hint + " " + help->text() : QString{});
    });
    pages->addWidget(empty);
    pages->addWidget(body);
    host->setWidget(pages);
    panels.append(pages);
  };
  panel(dock, preview, tr("Select an asset to see its preview."));
  panel(list, files->parentWidget(), tr("Select an asset to see its files."));
  scroll = new QScrollArea(details);
  scroll->setWidgetResizable(true);
  scroll->setMinimumSize(60, 20);
  scroll->setFrameShape(QFrame::NoFrame);
  auto* content = new QWidget;
  auto* layout = new QVBoxLayout(content);
  // Minimum only: the content follows the viewport width and scrolls once a
  // draft or section needs more height. SetMinAndMaxSize pinned it to its hint.
  layout->setSizeConstraint(QLayout::SetMinimumSize);
  heading = plain();
  heading->setObjectName("assetDetails");
  heading->setContextMenuPolicy(Qt::CustomContextMenu);
  connect(heading, &QWidget::customContextMenuRequested, this, [this](QPoint at) {
    if (heading->text().isEmpty()) return;
    auto* popup = new QMenu(heading);
    popup->setAttribute(Qt::WA_DeleteOnClose);
    popup->addAction(tr("Copy value"), [text = heading->text()] { QApplication::clipboard()->setText(text); });
    popup->popup(heading->mapToGlobal(at));
  });
  auto font = heading->font();
  font.setBold(true);
  font.setPointSizeF(font.pointSizeF() * 1.4);
  heading->setFont(font);
  layout->addWidget(heading);
  fields = new QVBoxLayout;
  layout->addLayout(fields);
  layout->addStretch();
  scroll->setWidget(content);
  scroll->viewport()->installEventFilter(this);
  panel(details, scroll, tr("Select an asset to see its details."));
  auto* options = new QToolButton;
  QPixmap icon(16, 16);
  icon.fill(Qt::transparent);
  {
    QPainter p(&icon);
    p.setPen(QPen(options->palette().color(QPalette::ButtonText), 2));
    for (int y : {3, 8, 13}) p.drawLine(1, y, 15, y);
  }
  options->setIcon(icon);
  options->setAccessibleName(tr("Preview options"));
  options->setObjectName("previewOptions");
  auto* title = new DockTitle(dock, options);
  dock->setTitleBarWidget(title);
  connect(options, &QToolButton::clicked, this, [this, options] { menu(options, {0, options->height()}, true); });
  for (QWidget* target : {static_cast<QWidget*>(title), static_cast<QWidget*>(options)}) {
    target->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(target, &QWidget::customContextMenuRequested, this, [this, target](QPoint p) { menu(target, p, true); });
  }
  connect(c->model, &QAbstractItemModel::modelAboutToBeReset, this, &Inspector::reset);
}
Inspector::~Inspector() { cancel(); }
void Inspector::cancel() {
  reads.request_stop();
  images.request_stop();
  neighbors.request_stop();
}
void Inspector::setup(QWidget* parent) {
  preview = new QWidget(parent);
  auto* layout = new QVBoxLayout(preview);
  layout->setContentsMargins(3, 2, 3, 2);
  canvas = new Canvas(preview);
  canvas->setObjectName("imageCanvas");
  canvas->setProperty("empty", true);
  layout->addWidget(canvas, 1);
  note = plain();
  note->setAlignment(Qt::AlignCenter);
  note->setObjectName("previewReason");
  layout->addWidget(note);
  preview->setFocusPolicy(Qt::StrongFocus);
  preview->setAccessibleName(tr("Preview"));
  imageControls = new QWidget(preview);
  imageControls->setObjectName(owner ? "viewerImages" : "previewImages");
  auto* bar = new QHBoxLayout(imageControls);
  bar->setContentsMargins(0, 0, 0, 0);
  const auto arrow = [&](Qt::ArrowType type, const QString& name, int delta) {
    auto* button = new QToolButton(imageControls);
    button->setArrowType(type);
    button->setToolTip(name);
    button->setAccessibleName(name);
    button->setFocusPolicy(Qt::StrongFocus);
    connect(button, &QToolButton::clicked, this, [this, delta] { stepPicture(delta); });
    bar->addWidget(button);
    return button;
  };
  previousImage = arrow(Qt::LeftArrow, tr("Previous image"), -1);
  nextImage = arrow(Qt::RightArrow, tr("Next image"), 1);
  pictures = new QComboBox(imageControls);
  pictures->setAccessibleName(tr("Images"));
  pictures->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
  pictures->setObjectName("pictures");
  bar->addWidget(pictures, 1);
  coverButton = new QPushButton(tr("Set as Cover"));
  coverButton->setObjectName("setCover");
  coverButton->setToolTip(window->options.safe ? tr("Safe mode: library changes are disabled.") :
                                              tr("Choose this image as the asset cover."));
  coverButton->setEnabled(false);
  bar->addWidget(coverButton);
  connect(coverButton, &QPushButton::clicked, this, &Inspector::setCurrentCover);
  connect(window->drafts, &DraftQueue::committed, this, [this](const QString& id, const app::EditDraft& current) {
    nearby.clear();
    thumbs.clear();
    if (data.empty() || get(data.at("asset"), "id") != id) return;
    data["asset"]["metadata"] = current.base.at("metadata");
    data["revision"] = data["asset"]["revision"] = current.batch.revision;
    data["manifest_sha256"] = current.batch.manifest_sha256;
    data["primary_preview"] = current.base.value("primary_preview", Json(nullptr));
  });
  connect(window->drafts, &DraftQueue::changed, this, [this](const QString& id) {
    if (!data.empty() && (id.isEmpty() || id == get(data.at("asset"), "id"))) refreshDraft();
  }, Qt::QueuedConnection);
  imageControls->hide();
  layout->addWidget(imageControls);
  if (!owner) {
    preview->installEventFilter(this);
    for (auto* child : preview->findChildren<QWidget*>()) child->installEventFilter(this);
  }
  auto* panel = new QWidget(parent);
  auto* box = new QVBoxLayout(panel);
  box->setContentsMargins(2, 2, 2, 2);
  filter = new QComboBox;
  filter->setObjectName("fileFilter");
  filter->addItems({tr("All"), tr("Models"), tr("Images"), tr("Other")});
  box->addWidget(filter);
  files = new QTreeWidget;
  files->setObjectName("fileList");
  files->setRootIsDecorated(false);
  files->setTextElideMode(Qt::ElideMiddle);
  files->setHeaderLabels({tr("Name"), tr("Type"), tr("Size")});
  files->setMinimumSize(40, 36);
  files->header()->setStretchLastSection(false);
  files->header()->setSectionResizeMode(0, QHeaderView::Stretch);
  for (int i : {1, 2}) files->header()->setSectionResizeMode(i, QHeaderView::ResizeToContents);
  box->addWidget(files, 1);
  connect(filter, &QComboBox::currentIndexChanged, this, [this](int n) {
    for (int i = 0; i < files->topLevelItemCount(); ++i) {
      auto* item = files->topLevelItem(i);
      item->setHidden(n && item->data(0, Qt::UserRole).toInt() != n);
    }
  });
  connect(files, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem* item) {
    if (item) showFile(files->indexOfTopLevelItem(item));
  });
  connect(pictures, &QComboBox::activated, this, [this](int n) {
    filter->setCurrentIndex(0);
    files->setCurrentItem(files->topLevelItem(pictures->itemData(n).toInt()));
  });
  files->setContextMenuPolicy(Qt::CustomContextMenu);
  connect(files, &QTreeWidget::customContextMenuRequested, this, [this](QPoint pos) {
    auto* item = files->itemAt(pos);
    if (!item) return;
    const auto& f = data.at("files").at(files->indexOfTopLevelItem(item));
    auto* popup = new QMenu(files);
    popup->setObjectName("fileMenu");
    popup->setAttribute(Qt::WA_DeleteOnClose);
    if (get(f, "kind") == "image") {
      const auto chosen = get(f, "id");
      auto* action = popup->addAction(tr("Set as Cover"), this, [this, chosen] { setCover(chosen); });
      action->setEnabled(canCover(chosen));
      action->setToolTip(coverButton->toolTip());
      popup->setToolTipsVisible(true);
    }
    popup->addAction(tr("Copy name"), [v = get(f, "original_name")] { QApplication::clipboard()->setText(v); });
    popup->addAction(tr("Copy path"), [v = get(f, "original_path")] { QApplication::clipboard()->setText(v); });
    popup->addAction(tr("Copy SHA-256"), [v = get(f, "sha256")] { QApplication::clipboard()->setText(v); });
    popup->popup(files->viewport()->mapToGlobal(pos));
  });
  preview->setContextMenuPolicy(Qt::CustomContextMenu);
  connect(preview, &QWidget::customContextMenuRequested, this, [this](QPoint p) { menu(preview, p, false); });
}

void Inspector::menu(QWidget* target, QPoint at, bool title) {
  auto* popup = new QMenu(target);
  popup->setAttribute(Qt::WA_DeleteOnClose);
  if (owner) {
    popup->addAction(tr("Open in New Window"), this, [this] { owner->showViewer(true, row, file); });
    popup->addAction(tr("Close"), screen, &QWidget::close);
  } else {
    auto* fit =
        popup->addAction(tr("Fit / 1:1"), this, [this] { appearance(canvas->background.toStdString(), !canvas->fit); });
    fit->setCheckable(true);
    fit->setChecked(canvas->fit);
    auto* backgrounds = popup->addMenu(tr("Background"));
    const QStringList labels{tr("Theme"), tr("Dark"), tr("Light"), tr("Checkerboard")};
    int i = 0;
    for (auto id : {"theme", "dark", "light", "checkerboard"}) {
      auto* action = backgrounds->addAction(labels[i++], this, [this, id] { appearance(id, canvas->fit); });
      action->setCheckable(true);
      action->setChecked(canvas->background == id);
    }
    popup->addSeparator();
    if (title)
      popup->addAction(tr("Preview Settings…"), this, [this] { window->settingsDialog(false, true); });
    else
      popup->addAction(window->actions.at("asset.open"));
  }
  popup->popup(target->mapToGlobal(at));
}
void Inspector::appearance(std::string background, bool fit) {
  canvas->background = QString::fromStdString(background);
  canvas->fit = fit;
  canvas->update();
}
void Inspector::capture(app::Workspace& w) const {
  w.preview_background = canvas->background.toStdString();
  w.preview_fit = canvas->fit;
  for (auto& id : collapsed) w.details_collapsed.push_back(id.toStdString());
  std::sort(w.details_collapsed.begin(), w.details_collapsed.end());
}
void Inspector::restore(const app::Workspace& w) {
  appearance(w.preview_background, w.preview_fit);
  collapsed.clear();
  for (auto& id : w.details_collapsed) collapsed.insert(QString::fromStdString(id));
  if (row >= 0 && !data.empty()) refreshDraft();
}
void Inspector::clearFields() {
  if (!fields) return;
  dockInput = nullptr;
  while (auto* item = fields->takeAt(0)) {
    if (auto* widget = item->widget()) {
      widget->hide();
      widget->setParent(nullptr);
      widget->deleteLater();
    }
    delete item;
  }
}
void Inspector::badges(QStringList list, bool alert) {
  if (list.isEmpty()) return;
  auto* line = plain();
  line->setTextFormat(Qt::RichText);
  QStringList parts;
  const auto bg = line->palette().color(alert ? QPalette::Highlight : QPalette::AlternateBase).name();
  auto fg = line->palette().color(alert ? QPalette::HighlightedText : QPalette::Text).name();
  for (auto& value : list)
    parts << "<span style='background:" + bg + ";color:" + fg + ";'>&nbsp;" + value.toHtmlEscaped() + "&nbsp;</span>";
  line->setText(parts.join("  "));
  copyMenu(line, list.join(", "));
  fields->addWidget(line);
}
void Inspector::propertyRow(QVBoxLayout* layout, QString name, QString value, bool mono, bool filename) {
  if (value.isEmpty()) return;
  auto* form = qobject_cast<QFormLayout*>(layout->property("rows").value<QObject*>());
  if (!form) {
    form = new QFormLayout;
    form->setRowWrapPolicy(QFormLayout::WrapLongRows);
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    layout->addLayout(form);
    layout->setProperty("rows", QVariant::fromValue<QObject*>(form));
  }
  auto* key = new QLabel;
  key->setTextFormat(Qt::PlainText);
  key->setText(name);
  key->setWordWrap(true);
  auto pal = key->palette();
  pal.setColor(QPalette::WindowText, pal.color(QPalette::PlaceholderText));
  key->setPalette(pal);
  const auto shown = filename ? visibleName(value) : value;
  auto* v = plain(shown);
  v->setMinimumWidth(v->fontMetrics().horizontalAdvance("00000000"));
  if (mono) v->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
  v->setToolTip(filename ? "<qt>" + shown.toHtmlEscaped() + "</qt>" : value.toHtmlEscaped());
  v->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
  copyMenu(v, value);
  form->addRow(key, v);
}
void Inspector::arrangeProperties() {
  const auto forms = scroll->widget()->findChildren<QFormLayout*>();
  int widest = 0;
  for (auto* form : forms) {
    for (int i = 0; i < form->rowCount(); ++i) {
      if (auto* item = form->itemAt(i, QFormLayout::LabelRole))
        widest = std::max(widest, item->widget()->sizeHint().width());
    }
  }
  // Leave room for a readable value after the widest label.
  const bool narrow = scroll->viewport()->width() < widest + heading->fontMetrics().horizontalAdvance("000000000000");
  for (auto* form : forms) {
    const auto policy = narrow ? QFormLayout::WrapAllRows : QFormLayout::DontWrapRows;
    if (form->rowWrapPolicy() != policy) form->setRowWrapPolicy(policy);
    for (int i = 0; i < form->rowCount(); ++i) {
      if (auto* item = form->itemAt(i, QFormLayout::LabelRole)) item->widget()->setMinimumWidth(narrow ? 0 : widest);
    }
  }
}
bool Inspector::canEdit() const {
  return window->drafts->editable() && !data.empty() && row >= 0 && row < catalog->model->rowCount() &&
         catalog->model->row(row).library == catalog->library && !catalog->model->row(row).trashed && !data.value("in_trash", false);
}
QString Inspector::editHint() const {
  if (row >= 0 && row < catalog->model->rowCount() &&
      (catalog->model->row(row).trashed || (!data.empty() && data.value("in_trash", false))))
    return tr("Restore this asset from Trash to edit it.");
  if (row >= 0 && row < catalog->model->rowCount() && catalog->model->row(row).library != catalog->library)
    return tr("Make this library current to edit its assets.");
  if (window->options.safe) return tr("Safe mode: library changes are disabled.");
  if (!window->config.writable) return tr("Settings are read-only.");
  return {};
}
bool Inspector::canCover(const QString& id) const {
  if (id.isEmpty() || !canEdit()) return false;
  for (const auto& f : field(data, "files"))
    if (get(f, "id") == id && get(f, "kind") == "image")
      return get(window->drafts->overlay(data), "primary_preview") != id;
  return false;
}

void Inspector::syncCover() {
  const bool enabled = canCover(file);
  const auto hint = editHint();
  coverButton->setToolTip(hint.isEmpty() ? tr("Choose this image as the asset cover.") : hint);
  if (detailsCover) detailsCover->setToolTip(coverButton->toolTip());
  coverButton->setEnabled(enabled);
  if (detailsCover) detailsCover->setEnabled(enabled);
  emit editActionsChanged();
}

void Inspector::setCover(const QString& id) {
  if (!canCover(id)) return;
  window->drafts->add(data, {"cover", "set", {}, {{"value", id.toStdString()}}, {}, {}});
  syncCover();
}

void Inspector::refreshDraft() {
  if (data.empty() || row < 0 || row >= catalog->model->rowCount()) return;
  const auto doc = catalog->model->row(row).library == catalog->library ? window->drafts->overlay(data) : data;
  const auto& asset = doc.at("asset");
  auto title = get(field(asset, "metadata"), "title");
  if (title.isEmpty()) title = get(asset, "id");
  const auto& a = catalog->model->row(row);
  heading->setText(title + (owner ? "  " + states(a).join(" · ") : QString()) +
                   (owner && a.edit != AssetRow::Clean ? " · " + a.editText() : QString()));
  render(doc);
  syncEditor(a.library == catalog->library ? doc : J{});
  syncCover();
}

QString Inspector::originalName(const QString& id) const {
  for (const auto& item : field(data, "files"))
    if (get(item, "id") == id) return visibleName(get(item, "original_name"));
  return {};
}

void Inspector::suggestions(QVBoxLayout* box, const Json& doc) {
  const auto& a = catalog->model->row(row);
  const auto& items = field(doc, "suggestions");
  if (items.empty()) return;
  box->parentWidget()->setObjectName("suggestions");
  const bool enabled = canEdit() && !window->drafts->reviewing(a.id);
  auto button = [&](QBoxLayout* layout, QString name, QString title, std::string op, Json rows) {
    auto* b = new QPushButton(title);
    b->setObjectName(name);
    b->setAccessibleName(title);
    b->setEnabled(enabled);
    if (!canEdit()) b->setToolTip(editHint());
    connect(b, &QPushButton::clicked, this, [this, rows = std::move(rows), op] {
      window->drafts->review(data, rows, op);
    });
    layout->addWidget(b);
    return b;
  };
  auto* all = new QHBoxLayout;
  box->addLayout(all);
  if (std::any_of(items.begin(), items.end(), [](const auto& item) { return item.value("problem", "").empty(); }))
    button(all, "confirmAll", tr("Confirm all"), "confirm", items);
  button(all, "dismissAll", tr("Dismiss all"), "dismiss", items);
  for (const auto& s : items) {
    auto target = get(field(s, "target"), "field");
    if (target.isEmpty()) target = get(field(s, "target"), "field_id");
    if (target.isEmpty()) target = get(s, "target");
    if (get(s, "owner_scope") != "asset") target.prepend(get(s, "owner_scope") + " " + get(s, "owner_id") + " · ");
    const auto& proposed = field(s, "value");
    const auto value = proposed.is_array() ? values(proposed).join(", ") : str(proposed);
    auto title = tr("? Suggested %1 · %2").arg(target, value);
    auto* label = plain(title);
    box->addWidget(label);
    auto basis = tr("%1 %2 · Basis %3 · Confidence %4").arg(get(s, "handler"), get(s, "handler_version"),
                                                            get(s, "basis"), get(s, "confidence"));
    box->addWidget(plain(basis));
    auto state = a.library == catalog->library ? window->drafts->decision(a.id, s.at("snapshot")) : QString{};
    if (!state.isEmpty()) box->addWidget(plain(state));
    auto* line = new QHBoxLayout;
    box->addLayout(line);
    auto rows = Json::array({s});
    const auto problem = s.value("problem", "");
    if (problem.empty()) {
      button(line, "confirmSuggestion", tr("Confirm"), "confirm", rows)->setAccessibleDescription(title);
      button(box, "rejectSuggestion", tr("Record rejection"), "reject", rows)->setAccessibleDescription(title);
    }
    auto* dismiss = button(line, "dismissSuggestion", tr("Dismiss"), "dismiss", rows);
    dismiss->setAccessibleDescription(title);
    if (!problem.empty()) {
      auto reason = guiMessage(problem);
      label->setToolTip(reason);
      dismiss->setToolTip(reason);
      dismiss->setAccessibleDescription(title + " · " + reason);
    }
  }
}

void Inspector::render(const Json& doc) {
  if (!fields || dockInput) return;
  const auto* focus = QApplication::focusWidget();
  const auto focused = focus && scroll->isAncestorOf(focus) ? focus->objectName() : QString();
  const auto offset = scroll->verticalScrollBar()->value();
  clearFields();
  heading->hide();
  const auto& a = catalog->model->row(row);
  auto* edit = new QPushButton(tr("Edit details…"));
  edit->setObjectName("editDetails");
  edit->setToolTip(editHint());
  const bool foreign = a.library != catalog->library;
  if (foreign) {
    fields->addWidget(plain(tr("Library: %1").arg(a.libraryName)));
    edit->setText(tr("Make Library Current and Edit"));
    edit->setEnabled(window->available("asset.switch_edit"));
  }
  if (foreign) connect(edit, &QPushButton::clicked, window, &MainWindow::editOther);
  else connect(edit, &QPushButton::clicked, this, &Inspector::openEditor);
  fields->addWidget(edit);
  auto original = [this](const QString& id) { return originalName(id); };
  if (a.edit != AssetRow::Clean) {
    auto* info = plain(window->drafts->summary(a.id, original));
    info->setObjectName("draftSummary");
    info->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
    info->installEventFilter(this);
    fields->addWidget(info);
    if (a.edit == AssetRow::Failed) {
      auto* actions = new QWidget;
      auto* line = new QHBoxLayout(actions);
      line->setContentsMargins(0, 0, 0, 0);
      auto* retry = new QPushButton(tr("Retry"));
      retry->setObjectName("draftRetry");
      auto* discard = new QPushButton(tr("Discard"));
      connect(retry, &QPushButton::clicked, this, [this, id = a.id] { window->drafts->retry(id); });
      connect(discard, &QPushButton::clicked, this, [this, id = a.id] { window->drafts->discard(id); });
      line->addWidget(retry);
      line->addWidget(discard);
      fields->addWidget(actions);
    }
  }
  const auto rows = details(doc);
  QList<Detail> missing;
  auto addRows = [&](QVBoxLayout* box, const QString& sectionId) {
    for (const auto& entry : rows) {
      if (entry.section != sectionId) continue;
      if (editing == entry.key) dockInput = fieldEditor(box, entry, true);
      else if (sectionId.isEmpty() || !entry.missing() || entry.changed()) readRow(box, entry);
      else if (entry.supported()) missing.append(entry);
    }
  };
  auto* main = new QWidget;
  main->setObjectName("classificationEditor");
  auto* top = new QVBoxLayout(main);
  top->setContentsMargins(0, 0, 0, 0);
  addRows(top, {});
  fields->addWidget(main);
  badges(a.formats.split(", ", Qt::SkipEmptyParts));
  badges(states(a), true);
  const auto& asset = field(doc, "asset");
  const auto& m = field(asset, "metadata");
  auto section = [&](QString id, QString title, auto fill) {
    auto* body = new QWidget;
    body->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Minimum);
    auto* layout = new QVBoxLayout(body);
    layout->setContentsMargins(4, 0, 0, 4);
    fill(layout);
    if (!layout->count()) {
      delete body;
      return;
    }
    auto* toggle = new QToolButton;
    toggle->setText(title);
    toggle->setAutoRaise(true);
    toggle->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    toggle->setObjectName("section-" + id);
    auto apply = [=, this] {
      // Only the optional field list starts closed in existing workspaces.
      bool closed = id == "missing" ? !collapsed.contains("missing-open") : collapsed.contains(id);
      body->setVisible(!closed);
      toggle->setArrowType(closed ? Qt::RightArrow : Qt::DownArrow);
    };
    connect(toggle, &QToolButton::clicked, this, [this, id, apply] {
      const auto flag = id == "missing" ? QString("missing-open") : id;
      if (!collapsed.remove(flag)) collapsed.insert(flag);
      apply();
    });
    fields->addWidget(toggle);
    fields->addWidget(body);
    apply();
  };
  section("suggestions", tr("Suggestions"), [&](QVBoxLayout* box) {
    suggestions(box, doc);
  });
  section("description", tr("Description"), [&](auto* box) { addRows(box, "description"); });
  section("properties", tr("Properties"), [&](auto* box) {
    propertyRow(box, tr("Files"), QLocale().toString(a.files));
    propertyRow(box, tr("Size"), a.sizeText());
    propertyRow(box, tr("Added"), a.created);
    propertyRow(box, tr("Modified"), get(asset, "modified_at"));
    addRows(box, "properties");
    box->setProperty("rows", {});
    propertyRow(box, tr("Revision"), get(asset, "revision"));
    propertyRow(box, tr("ID"), a.id, true);
    propertyRow(box, tr("Status"), get(doc, "health_detail"));
  });
  section("authors", tr("Authors && License"), [&](auto* box) {
    addRows(box, "authors");
    const auto& publisher = field(m, "publisher");
    propertyRow(box, tr("Publisher"), get(publisher, "name"));
    propertyRow(box, tr("URL"), get(publisher, "url"));
  });
  section("links", tr("Links"), [&](auto* box) { addRows(box, "links"); });
  section("fields", tr("Custom fields"), [&](auto* box) { addRows(box, "fields"); });
  section("origin", tr("Origin"), [&](auto* box) {
    for (auto& source : field(field(doc, "origin"), "sources")) {
      propertyRow(box, tr("Source"), get(source, "kind"));
      propertyRow(box, tr("Name"), get(source, "name"));
      propertyRow(box, tr("URL"), get(source, "url"));
      propertyRow(box, tr("ID"), get(source, "id"), true);
    }
    for (auto& input : field(doc, "inputs"))
      for (auto& object : field(input, "objects")) propertyRow(box, tr("Original name"), get(object, "name"), false, true);
  });
  section("cover", tr("Cover"), [&](auto* box) {
    const auto chosen = get(doc, "primary_preview");
    auto name = original(chosen);
    propertyRow(box, tr("Cover"), name.isEmpty() ? tr("automatic") : name, false, true);
    detailsCover = new QPushButton(tr("Set as Cover"));
    detailsCover->setObjectName("detailsCover");
    detailsCover->setToolTip(coverButton->toolTip());
    connect(detailsCover, &QPushButton::clicked, this, &Inspector::setCurrentCover);
    box->addWidget(detailsCover);
  });
  section("missing", tr("Not filled in (%1)").arg(missing.size()), [&](auto* box) {
    for (const auto& entry : missing) {
      auto* add = new QPushButton(tr("+ %1").arg(entry.title));
      add->setObjectName("fill-" + entry.key);
      add->setEnabled(canEdit());
      connect(add, &QPushButton::clicked, this, [this, entry] { startRow(entry); });
      box->addWidget(add);
    }
  });
  arrangeProperties();
  if (!focused.isEmpty() && !dockInput)
    if (auto* next = scroll->findChild<QWidget*>(focused)) next->setFocus();
  scroll->verticalScrollBar()->setValue(offset);
  if (a.library != catalog->library) return;
  const auto changes = window->drafts->changeCount(a.id);
  if (!changes) return;
  auto* count = plain(tr("%1 unwritten changes").arg(changes));
  count->setObjectName("changeCount");
  fields->addWidget(count);
  auto* write = new QPushButton(tr("Write changes"));
  write->setObjectName("writeDetails");
  write->setEnabled(changes && window->drafts->canWrite());
  connect(write, &QPushButton::clicked, window->drafts, &DraftQueue::writeAll);
  fields->addWidget(write);
  auto* discard = new QPushButton(tr("Discard"));
  discard->setEnabled(changes && window->drafts->canDiscard());
  connect(discard, &QPushButton::clicked, this, [this, id = a.id] { window->drafts->discard(id); });
  fields->addWidget(discard);

}
void Inspector::summary(QList<int> rows) {
  if (catalog->foreignSelection()) {
    fields->addWidget(plain(tr("Editing requires a selection from the current library only.")));
    emit detailsReady();
    return;
  }
  auto token = reads.get_token();
  std::vector<std::string> ids;
  qint64 count = 0;
  quint64 size = 0;
  bool complete = true;
  for (int i : rows) {
    const auto& a = catalog->model->row(i);
    ids.push_back(a.id.toStdString());
    count += a.files;
    bool ok;
    auto bytes = a.bytes.toULongLong(&ok);
    if (!ok || bytes > UINT64_MAX - size)
      complete = false;
    else
      size += bytes;
  }
  background(
      this, catalog->root, catalog->library, window->options.safe, token,
      [ids = std::move(ids), token](Session& session) {
        return take(session.editor_selection(ids, token));
      },
      [this, count, size, complete](J result, QString error) {
        if (!result.is_null()) selectionEditor(result);
        if (result.is_null() || !complete) fields->addWidget(plain(tr("Incomplete") + " " + error));
        fields->addWidget(plain(tr("Files: %1").arg(QLocale().toString(count))));
        if (complete) fields->addWidget(plain(tr("Size: %1 bytes").arg(QLocale().toString(size))));
        emit detailsReady();
      });
}
void Inspector::showPanels(bool selected) {
  for (auto* pages : panels) pages->setCurrentIndex(selected ? 1 : 0);
}
void Inspector::reset() {
  cancel();
  if (viewer) viewer->close();
  if (separate) separate->close();
  // Keep the live form while the catalog looks up the selected IDs again.
  // No row number or cached detail from the old ordering remains usable.
  if (catalog->job == Catalog::Restore) {
    // Never offer decisions on stale counts while the new query is pending.
    if (mixed && !restoreMixed) {
      restoreMixed = rememberInputs();
      clearFields();
    }
    row = -1;
    nearby.clear();
    thumbs.clear();
    return;
  }
  clearSelection();
  showPanels(false);
}
void Inspector::clearSelection() {
  cancel();
  mixedIds.clear();
  mixed.reset();
  restoreMixed = {};
  row = -1;
  editing.clear();
  data.clear();
  syncEditor({});
  file.clear();
  nearby.clear();
  thumbs.clear();
  heading->show();
  heading->clear();
  canvas->setProperty("empty", true);
  clearFields();
  files->clear();
  filter->setCurrentIndex(0);
  pictures->clear();
  imageControls->hide();
  note->clear();
  canvas->image = {};
  canvas->painted = {};
  canvas->update();
}
void Inspector::select() {
  const int n = catalog->selectionCount();
  showPanels(n > 0);
  int current = catalog->selection->currentIndex().row();
  if (n == 1 && !catalog->selection->isRowSelected(current))
    current = catalog->selection->selectedRows().value(0).row();
  if (n == 1 && current >= 0 && current == row) return;
  if (n == 1 && current >= 0) {
    load(current);
    return;
  }
  QSet<QString> ids;
  if (n > 1)
    for (const auto& index : catalog->selection->selectedRows())
      ids.insert(catalog->model->row(index.row()).id);
  if (mixed && ids == mixedIds) {
    if (!restoreMixed) return;
    cancel();
  } else clearSelection();
  if (n > 1) {
    mixedIds = std::move(ids);
    heading->setText(tr("%1 assets selected").arg(QLocale().toString(n)));
    note->setText(heading->text());
    reads = std::stop_source{};
    QTimer::singleShot(0, this, [this, token = reads.get_token()] {
      if (token.stop_requested()) return;
      QList<int> rows;
      for (auto& idx : catalog->selection->selectedRows()) rows.append(idx.row());
      summary(rows);
    });
  }
}
void Inspector::detailsError(QString error) {
  window->recordMessage(error, am::log::Level::error);
  note->setText(error);
  if (fields) fields->addWidget(plain(error));
}
void Inspector::load(int i, QString selected) {
  if (i < 0 || i >= catalog->model->rowCount()) return;
  cancel();
  reads = std::stop_source{};
  neighbors = std::stop_source{};
  row = i;
  canvas->setProperty("empty", false);
  file = selected;
  waiting = false;
  canvas->image = thumbs.value(i);
  canvas->painted = {};
  if (!canvas->image.isNull()) canvas->painted = [this] { emit frameReady(); };
  canvas->update();
  files->clear();
  filter->setCurrentIndex(0);
  pictures->clear();
  imageControls->hide();
  const auto& a = catalog->model->row(i);
  const bool same = fields && editedAsset() == a.id && data.value("library_id", "") == a.library.toStdString();
  if (!same) {
    if (fields) heading->show();
    mixedIds.clear();
    mixed.reset();
    restoreMixed = {};
    editing.clear();
    data.clear();
    syncEditor({});
    clearFields();
  }
  note->clear();
  heading->setText(a.title + (owner ? "  " + states(a).join(" · ") : QString()));
  if (fields && !same) {
    badges(a.formats.split(", ", Qt::SkipEmptyParts));
    badges(states(a), true);
  }
  if (nearby.contains(i)) {
    populate(nearby.take(i));
    return;
  }
  auto token = reads.get_token();
  background(
      this, catalog->model->row(i).root.isEmpty() ? catalog->root : catalog->model->row(i).root,
      catalog->model->row(i).library, window->options.safe || catalog->model->row(i).library != catalog->library, token,
      [id = a.id.toStdString(), token](Session& s) { return take(s.details(id, token)); },
      [this](J result, QString error) {
        if (!error.isEmpty()) {
          detailsError(error);
          return;
        }
        populate(std::move(result));
      });
}
void Inspector::populate(Json doc) {
  doc["library_id"] = catalog->model->row(row).library.toStdString();
  data = std::move(doc);
  filter->setCurrentIndex(0);
  int i = 0;
  for (auto& f : field(data, "files")) {
    auto kind = get(f, "kind");
    const auto name = visibleName(get(f, "original_name"));
    auto* item = new QTreeWidgetItem(files, {name, get(f, "display_type"), get(f, "size_bytes")});
    item->setToolTip(0, pathTip(f));
    item->setData(0, Qt::UserRole, kind == "model" ? 1 : kind == "image" ? 2 : 3);
    if (kind == "image") pictures->addItem(name, i);
    ++i;
  }
  syncPictures();
  emit filesReady();
  refreshDraft();
  emit detailsReady();
  if (file.isEmpty())
    showImage(get(canEdit() ? window->drafts->overlay(data) : data, "primary_preview"));
  else
    for (int j = 0; j < i; ++j)
      if (get(data.at("files")[j], "id") == file) {
        files->setCurrentItem(files->topLevelItem(j));
        break;
      }
  if (owner) prefetch();
}
int Inspector::picturePosition(int fileIndex) const {
  int pos = 0;
  while (pos < pictures->count() && pictures->itemData(pos).toInt() < fileIndex) ++pos;
  return pos;
}

void Inspector::syncPictures() {
  const int current = files->indexOfTopLevelItem(files->currentItem());
  pictures->setCurrentIndex(pictures->findData(current));
  const int count = pictures->count();
  imageControls->setVisible(count > 0);
  const bool previous = count && pictures->itemData(0).toInt() < current;
  const bool next = count && pictures->itemData(count - 1).toInt() > current;
  if ((!previous && previousImage->hasFocus()) || (!next && nextImage->hasFocus()))
    pictures->setFocus();
  previousImage->setEnabled(previous);
  nextImage->setEnabled(next);
  syncCover();
}

void Inspector::stepPicture(int delta) {
  const int current = files->indexOfTopLevelItem(files->currentItem());
  // For a non-image, start at the insertion point in the ordered image list.
  const int selected = pictures->currentIndex();
  const int index = selected >= 0 ? selected + delta : picturePosition(current) - (delta < 0 ? 1 : 0);
  if (index < 0 || index >= pictures->count()) return;
  filter->setCurrentIndex(0);
  files->setCurrentItem(files->topLevelItem(pictures->itemData(index).toInt()));
}

void Inspector::showFile(int i) {
  if (i < 0) return;
  images.request_stop();
  const auto& f = data.at("files")[i];
  if (file != get(f, "id")) {
    canvas->image = {};
    canvas->painted = {};
    canvas->update();
  }
  file = get(f, "id");
  syncPictures();
  if (get(f, "kind") == "model") {
    canvas->image = {};
    canvas->painted = [this] { emit frameReady(); };
    canvas->update();
    note->setText(tr("3D preview: M6a"));
    return;
  }
  showImage(file);
}
void Inspector::showImage(QString chosen) {
  images.request_stop();
  images = std::stop_source{};
  auto token = images.get_token();
  if (!chosen.isEmpty() && !owner) {
    canvas->image = {};
    canvas->update();
  }
  note->clear();
  auto id = catalog->model->row(row).id.toStdString();
  background(
      this, catalog->model->row(row).root.isEmpty() ? catalog->root : catalog->model->row(row).root,
      catalog->model->row(row).library, window->options.safe || catalog->model->row(row).library != catalog->library, token,
      [id, chosen, token](Session& s) {
        return take(chosen.isEmpty() ? s.thumbnail(id, 512, token) : s.file_thumbnail(id, chosen.toStdString(), token));
      },
      [this, id, token](app::Thumbnail result, QString error) {
        if (!error.isEmpty()) {
          detailsError(error);
          return;
        }
        if (!result.reason.empty()) {
          note->setText(why(result.reason));
          window->recordMessage(note->text(), am::log::Level::warning);
          canvas->painted = [this] { emit frameReady(); };
          canvas->update();
          return;
        }
        file = QString::fromStdString(result.file_id);
        for (int i = 0; i < files->topLevelItemCount(); ++i)
          if (get(data.at("files")[i], "id") == file) {
            QSignalBlocker block(files);
            auto* item = files->topLevelItem(i);
            files->setCurrentItem(item);
            // A successful decode can identify an image with an unknown extension.
            if (pictures->findData(i) < 0) pictures->insertItem(picturePosition(i), item->text(0), i);
            syncPictures();
            break;
          }
        // A prefetched frame or the current full image can already be visible.
        if (canvas->image.isNull()) {
          canvas->image = pixels(result);
          canvas->painted = [this] { emit frameReady(); };
        }
        canvas->update();
        emit imageReady(false);
        background(
            this, catalog->model->row(row).root.isEmpty() ? catalog->root : catalog->model->row(row).root,
      catalog->model->row(row).library, window->options.safe || catalog->model->row(row).library != catalog->library, token,
            [id, f = file.toStdString(), token](Session& s) {
              auto full = take(s.image_file(id, f, INT_MAX, token));
              // Share the raster with Qt without another full-size allocation on the GUI thread.
              QImage image;
              if (!full.pixels.rgba.empty()) {
                auto* pixels = new am::image::Raster(std::move(full.pixels));
                image = QImage(
                    reinterpret_cast<uchar*>(pixels->rgba.data()), pixels->width, pixels->height,
                    QImage::Format_RGBA8888, [](void* p) { delete static_cast<am::image::Raster*>(p); }, pixels);
              }
              return std::make_pair(image, why(full.reason));
            },
            [this](std::pair<QImage, QString> full, QString problem) {
              if (!problem.isEmpty() || full.first.isNull()) {
                note->setText(problem.isEmpty() ? full.second : problem);
                window->recordMessage(note->text(), am::log::Level::warning);
                return;
              }
              canvas->image = std::move(full.first);
              canvas->update();
              emit imageReady(true);
            });
      });
}

Inspector::Inspector(Catalog* c, MainWindow* w, QWidget* host, Inspector* source)
    : QObject(host), catalog(c), window(w), owner(source), screen(host) {
  pool = source->pool;
  beforeRead = source->beforeRead;
  imageLimit = source->imageLimit;
  setup(host);
  appearance(source->canvas->background.toStdString(), source->canvas->fit);
  auto* layout = new QVBoxLayout(host);
  auto* bar = new QHBoxLayout;
  heading = plain();
  heading->setObjectName("viewerTitle");
  bar->addWidget(heading, 1);
  layout->addLayout(bar);
  auto* button = new QPushButton(tr("Open in New Window"));
  bar->addWidget(button);
  button->setVisible(!host->isWindow());
  connect(button, &QPushButton::clicked, this, [this] { owner->showViewer(true, row, file); });
  auto* close = new QPushButton(tr("Close"));
  bar->addWidget(close);
  connect(close, &QPushButton::clicked, host, &QWidget::close);
  auto* split = new QSplitter;
  split->addWidget(preview);
  split->addWidget(files->parentWidget());
  split->setStretchFactor(0, 1);
  split->setObjectName("viewerSplit");
  QList<int> sizes{800, 260};
  if (!window->options.safe) {
    const auto& config = window->config.data;
    const auto stored = QString::fromStdString(host->isWindow() ? config.separate_viewer_split : config.viewer_split);
    auto parts = stored.split(',');
    if (parts.size() == 2) {
      const auto first = parts[0].toInt(), second = parts[1].toInt();
      if (first > 0 && first <= QWIDGETSIZE_MAX && second > 0 && second <= QWIDGETSIZE_MAX)
        sizes = {first, second};
    }
  }
  split->setSizes(sizes);
  layout->addWidget(split, 1);
  if (catalog->selectionCount() > 1) {
    for (auto& idx : catalog->selection->selectedRows()) subset.append(idx.row());
    std::sort(subset.begin(), subset.end());
  }
  connect(catalog->model, &AssetListModel::inserted, this, [this](int) {
    if (waiting)
      navigate(1);
    else
      prefetch();
  });
  connect(this, &Inspector::frameReady, owner, &Inspector::viewerPainted);
  qApp->installEventFilter(this);
}
void Inspector::open(bool external) {
  int i = catalog->selection->currentIndex().row();
  if (!catalog->selection->isRowSelected(i)) i = catalog->selection->selectedRows().value(0).row();
  showViewer(external, i, row == i ? file : QString());
}
void Inspector::showViewer(bool external, int index, const QString& selected) {
  if (index < 0 || index >= catalog->model->rowCount()) return;
  auto& host = external ? separate : viewer;
  if (host && host->isVisible()) {
    host->raise();
    host->activateWindow();
    return;
  }
  host = new QWidget(window, external ? Qt::Window : Qt::Widget);
  host->setObjectName(external ? "separateViewer" : "viewer");
  host->setWindowTitle(tr("Asset viewer"));
  host->setAttribute(Qt::WA_DeleteOnClose);
  host->setAutoFillBackground(true);
  host->setFocusPolicy(Qt::StrongFocus);
  if (external) {
    host->resize(window->size());
    if (!window->options.safe)
      host->restoreGeometry(QByteArray::fromBase64(QByteArray::fromStdString(window->config.data.viewer_geometry)));
  } else
    host->setGeometry(window->rect());
  auto* browser = new Inspector(catalog, window, host, this);
  host->show();
  host->raise();
  host->setFocus();
  if (index == row && !data.empty() && selected == file) {
    browser->nearby.insert(index, data);
    browser->thumbs.insert(index, canvas->image);
  }
  browser->load(index, selected);
}
void Inspector::saveGeometry() {
  if (window->options.safe) return;
  saveEditorGeometry();
  auto remember = [](QWidget* host, std::string& value) {
    if (!host) return;
    auto* split = host->findChild<QSplitter*>("viewerSplit");
    if (!split) return;
    auto sizes = split->sizes();
    if (sizes.size() == 2 && sizes[0] > 0 && sizes[1] > 0)
      value = std::to_string(sizes[0]) + "," + std::to_string(sizes[1]);
  };
  remember(viewer, window->config.data.viewer_split);
  remember(separate, window->config.data.separate_viewer_split);
  if (separate)
    window->config.data.viewer_geometry = separate->saveGeometry().toBase64().toStdString();
}
bool Inspector::eventFilter(QObject* obj, QEvent* event) {
  if (scroll && obj->property("detailRow").isValid() && rowEvent(obj, event)) return true;
  if (scroll && event->type() == QEvent::Resize) {
    if (obj == scroll->viewport()) arrangeProperties();
    if (auto* label = qobject_cast<QLabel*>(obj); label && label->objectName() == "draftSummary") {
      const int height = label->heightForWidth(label->width());
      if (height > 0 && label->minimumHeight() != height) label->setMinimumHeight(height);
    }
  }
  if (event->type() == QEvent::KeyPress && !QApplication::activePopupWidget()) {
    const auto* key = static_cast<QKeyEvent*>(event);
    auto* target = qobject_cast<QWidget*>(obj);
    if (target && (target == preview || preview->isAncestorOf(target)) &&
        key->modifiers() == Qt::NoModifier && (key->key() == Qt::Key_Left || key->key() == Qt::Key_Right)) {
      stepPicture(key->key() == Qt::Key_Right ? 1 : -1);
      return true;
    }
  }
  if (!screen || !screen->isVisible()) return false;
  if (obj == window && event->type() == QEvent::Resize && !screen->isWindow()) screen->setGeometry(window->rect());
  if (obj == screen && event->type() == QEvent::Close) {
    if (!data.empty() && !window->closed && data.value("library_id", "") == catalog->library.toStdString()) {
      window->drafts->leave(get(data.at("asset"), "id"));
      QTimer::singleShot(0, catalog->model, &AssetListModel::checkIndex);
    }
    cancel();
    owner->saveGeometry();
    if (!screen->isWindow() && !window->closed)
      catalog->view()->setFocus();
  }
  if (event->type() != QEvent::KeyPress) return false;
  auto* widget = qobject_cast<QWidget*>(obj);
  if (!widget || (widget != screen && !screen->isAncestorOf(widget)) || QApplication::activePopupWidget()) return false;
  const auto key = static_cast<QKeyEvent*>(event)->key();
  if (key == Qt::Key_Escape)
    screen->close();
  else if (key == Qt::Key_Right || key == Qt::Key_Left)
    navigate(key == Qt::Key_Right ? 1 : -1);
  else if (key == Qt::Key_Up || key == Qt::Key_Down) {
    int d = key == Qt::Key_Up ? -1 : 1;
    int i = files->indexOfTopLevelItem(files->currentItem());
    if (i < 0 && d < 0) i = files->topLevelItemCount();
    while (auto* item = files->topLevelItem(i += d))
      if (!item->isHidden()) {
        files->setCurrentItem(item);
        break;
      }
  } else
    return false;
  return true;
}
void Inspector::navigate(int delta) {
  int i = subset.empty() ? row + delta : subset.value(subset.indexOf(row) + delta, -1);
  if (i == catalog->model->rowCount() && catalog->model->more()) {
    waiting = true;
    catalog->model->fetch();
    return;
  }
  if (i >= 0 && i < catalog->model->rowCount()) {
    if (!data.empty() && data.value("library_id", "") == catalog->library.toStdString()) window->drafts->leave(get(data.at("asset"), "id"));
    load(i);
  }
}
void Inspector::prefetch() {
  if (row < 0) return;
  neighbors.request_stop();
  neighbors = std::stop_source{};
  auto token = neighbors.get_token();
  nearby.clear();
  thumbs.clear();
  for (int d : {-1, 1}) {
    int i = subset.empty() ? row + d : subset.value(subset.indexOf(row) + d, -1);
    if (i == catalog->model->rowCount() && catalog->model->more()) catalog->model->fetch();
    if (i < 0 || i >= catalog->model->rowCount()) continue;
    const auto id = catalog->model->row(i).id.toStdString();
    background(
        this, catalog->model->row(i).root.isEmpty() ? catalog->root : catalog->model->row(i).root,
      catalog->model->row(i).library, window->options.safe || catalog->model->row(i).library != catalog->library, token,
        [id, token](Session& s) {
          auto doc = take(s.details(id, token));
          auto thumb = take(s.thumbnail(id, 512, token));
          return std::make_pair(std::move(doc), pixels(thumb));
        },
        [this, i](std::pair<J, QImage> value, QString error) {
          if (error.isEmpty()) {
            nearby.insert(i, std::move(value.first));
            thumbs.insert(i, value.second);
          }
        });
  }
}
