#include "icons.hpp"
#include "file_drag.hpp"
#include "application_launch.hpp"
#include <QPlainTextEdit>
#include <QMimeData>
#include <QFileInfo>
#include "translations.hpp"
#include "window_rules.hpp"
#include <QActionGroup>
#include "separate_window.hpp"
#include "inspector.hpp"
#include "source_input.hpp"
#ifdef AM_WITH_RENDER3D
#include "model_panel.hpp"
#include "am/services/model_axis.hpp"
#endif
#include "job_center.hpp"
#include "file_actions.hpp"
#include "working_copies.hpp"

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
#include <QLineEdit>
#include <QMenu>
#include <QPainter>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QSplitter>
#include <QStackedWidget>
#include <QStyle>
#include <QStylePainter>
#include <QStyledItemDelegate>
#include <QGridLayout>
#include <QTableView>
#include <QToolButton>
#include <QVBoxLayout>
#include <algorithm>
#include <climits>
#include <optional>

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
QString pathTip(const J& file, const QString& viewer = {}) {
  auto paths = visibleName(get(file, "original_path")).toHtmlEscaped();
  for (const auto& other : field(file, "other_paths"))
    paths += "<br>" + visibleName(str(other)).toHtmlEscaped();
  if (!viewer.isEmpty()) paths += "<br>" + viewer.toHtmlEscaped();
  return "<qt><span style='white-space: pre-wrap'>" + paths + "</span></qt>";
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
    menu->addAction(icons::get(icons::Name::Copy), Inspector::tr("Copy Value"), [text] { QApplication::clipboard()->setText(text); });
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
class TitleButton final : public QToolButton {
 public:
  explicit TitleButton(icons::Name name) {
    setIconSize(QSize(icons::side, icons::side));
    setIcon(icons::get(name));
  }
};
// Rich text stores its colors, so it is written again for a new theme.
class Badges final : public QLabel {
 public:
  Badges(QStringList values, bool important) : list(std::move(values)), alert(important) {
    setTextFormat(Qt::RichText);
    if (alert) {
      setAccessibleName(list.join(", "));
      setResourceProvider([](const QUrl&) -> QVariant {
        return icons::get(icons::Name::TriangleAlert).pixmap(48, 48).toImage();
      });
    }
    // As in plain(): word wrap comes last.
    setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    setWordWrap(true);
    redraw();
  }
  void changeEvent(QEvent* event) override {
    QLabel::changeEvent(event);
    if (event->type() == QEvent::PaletteChange || event->type() == QEvent::FontChange) redraw();
  }

 private:
  void redraw() {
    QStringList parts;
    for (const auto& value : list) {
      const auto text = value.toHtmlEscaped();
      if (!alert) {
        parts << "<span style='background:" + palette().alternateBase().color().name() +
                     ";color:" + palette().text().color().name() + ";'>&nbsp;" + text + "&nbsp;</span>";
      } else if (value == Inspector::tr("In Trash") || value == Inspector::tr("Has suggestions")) {
        parts << text;
      } else {
        const auto color = rules::warningColor(palette()).name();
        const auto sign = QString("<img src='warning-%1' width='%2' height='%2' />")
                              .arg(color).arg(fontMetrics().ascent());
        parts << "<span style='color:" + color + ";'>" + sign + "&nbsp;" + text + "</span>";
      }
    }
    setText(parts.join("  "));
  }
  QStringList list;
  bool alert;
};
class DockTitle final : public QWidget {
 public:
  DockTitle(QDockWidget* dock, QToolButton* options, QToolButton* extra = nullptr) : QWidget(dock) {
    auto* bar = new QHBoxLayout(this);
    bar->setContentsMargins(5, 1, 1, 1);
    bar->addWidget(new QLabel(dock->windowTitle()), 1);
    bar->setSpacing(1);
    if (options) bar->addWidget(options);
    if (extra) bar->addWidget(extra);
    auto button = [&](icons::Name shape, QString name) {
      auto* b = new TitleButton(shape);
      b->setToolTip(name);
      b->setAccessibleName(name);
      bar->addWidget(b);
      return b;
    };
    connect(button(icons::Name::AppWindow, Inspector::tr("Float or dock")), &QToolButton::clicked, dock,
            [dock] { dock->setFloating(!dock->isFloating()); });
    connect(button(icons::Name::X, Inspector::tr("Close")), &QToolButton::clicked, dock,
            &QWidget::close);
    const int side = icons::side;
    for (auto* control : findChildren<QToolButton*>()) {
      control->setAutoRaise(true);
      control->setIconSize(QSize(side, side));
      control->setFixedSize(side + 4, side + 4);
    }
  }
};
}  // namespace
class Canvas final : public QWidget {
 public:
  QImage image;
  bool obscured = false;
  PicturePlace place = PicturePlace::preview;
  QString background = "theme";
  bool fit = true;
  std::function<void()> painted, opened;
  void mouseDoubleClickEvent(QMouseEvent* event) override {
    if (event->button() == Qt::LeftButton && !image.isNull() && opened) opened();
  }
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
      icons::get(icons::Name::FileType)
          .paint(&painter, rect().center().x() - 16, rect().center().y() - 16, 32, 32);
    } else {
      if (image.isNull()) return;
      const auto scaled = fit ? image.size().scaled(size(), Qt::KeepAspectRatio) : image.size() / devicePixelRatioF();
      QRect to(QPoint(), scaled);
      to.moveCenter(rect().center());
      painter.setRenderHint(QPainter::SmoothPixmapTransform, fit || obscured);
      painter.drawImage(to, pictureForPaint(image, obscured, place));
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
#ifdef AM_WITH_RENDER3D
  // A transfer between top-levels hides a dock temporarily. Only cancel if it stays closed.
  connect(dock, &QDockWidget::visibilityChanged, this, [this, dock](bool visible) {
    if (!visible) QTimer::singleShot(0, this, [this, dock = QPointer<QDockWidget>(dock)] {
      if (dock && dock->isHidden() && modelPanel) modelPanel->cancel();
    });
  });
#endif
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
        if (storageReadOnly) {
          if (!data.empty()) refreshDraft();
          window->fileActions->refresh();
        }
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
    const auto helpText = tr("Press F1 for help.");
    if (body == preview) {
      auto* help = new QPushButton(helpText, empty);
      help->setObjectName("panelHelp");
      help->setFlat(true);
      auto font = help->font();
      font.setUnderline(true);
      help->setFont(font);
      connect(help, &QPushButton::clicked, this, [this, host] { window->showHelp(helpTopic(host)); });
      box->addWidget(help, 0, Qt::AlignHCenter);
    } else {
      empty->setFocusPolicy(Qt::StrongFocus);
      empty->setAccessibleName(hint);
    }
    box->addStretch();
    connect(pages, &QStackedWidget::currentChanged, host, [host, hint, helpText](int index) {
      host->setAccessibleDescription(index == 0 ? hint + " " + helpText : QString{});
    });
    pages->addWidget(empty);
    pages->addWidget(body);
    host->setWidget(pages);
    panels.append(pages);
  };
  panel(dock, preview, tr("Select an asset to see its preview."));
  panel(list, files->parentWidget(), tr("Select an asset to see its files."));
  scroll = new QScrollArea(details);
  scroll->setAccessibleName(details->windowTitle());
  scroll->setWidgetResizable(true);
  scroll->setMinimumSize(scroll->fontMetrics().horizontalAdvance(tr("Authors && License")) +
                         3 * scroll->fontMetrics().height(), scroll->fontMetrics().height() * 3);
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
    popup->addAction(icons::get(icons::Name::Copy), tr("Copy Value"), [text = heading->text()] { QApplication::clipboard()->setText(text); });
    popup->popup(heading->mapToGlobal(at));
  });
  auto font = heading->font();
  font.setBold(true);
  font.setPointSizeF(font.pointSizeF() * 1.4);
  heading->setFont(font);
  layout->addWidget(heading);
  fields = new QVBoxLayout;
  // Keep the description in view below a wrapped tag list on an 800 px display.
  layout->setContentsMargins(6, 4, 6, 4);
  fields->setSpacing(2);
  layout->addLayout(fields);
  layout->addStretch();
  scroll->setWidget(content);
  scroll->viewport()->installEventFilter(this);
  panel(details, scroll, tr("Select an asset to see its details."));
  auto* options = new TitleButton(icons::Name::Menu);
  options->setAccessibleName(tr("Preview options"));
  options->setObjectName("previewOptions");
  auto* title = new DockTitle(dock, options);
  dock->setTitleBarWidget(title);
  plus = new TitleButton(icons::Name::Plus);
  plus->setObjectName("addFiles");
  plus->setAccessibleName(tr("Add Files…"));
  plus->hide();
  connect(plus, &QToolButton::clicked, this, [this] { window->fileActions->start("add", this); });
  list->setTitleBarWidget(new DockTitle(list, plus, copyOptions));
  window->fileActions->watch(list, this, {});
  for (auto* host : {details, w->findChild<QDockWidget*>("navigation"), w->findChild<QDockWidget*>("jobs")})
    host->setTitleBarWidget(new DockTitle(host, nullptr));
  connect(options, &QToolButton::clicked, this, [this, options] { menu(options, {0, options->height()}, true); });
  for (QWidget* target : {static_cast<QWidget*>(title), static_cast<QWidget*>(options)}) {
    target->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(target, &QWidget::customContextMenuRequested, this, [this, target](QPoint p) { menu(target, p, true); });
  }
  connect(c->model, &QAbstractItemModel::modelAboutToBeReset, this, &Inspector::reset);
}
Inspector::~Inspector() { cancel(); }
void Inspector::releasePicture() {
  if (!foregroundPicture) return;
  foregroundPicture->prioritizeView(this,false);
  foregroundPicture.clear();
}

void Inspector::cancel() {
  reads.request_stop();
  coverPending = false;
#ifdef AM_WITH_RENDER3D
  if (modelPanel) modelPanel->reset();
#endif
  images.request_stop();
  releasePicture();
  neighbors.request_stop();
}
namespace {
constexpr int externalRole = Qt::UserRole + 3;

// Read-only Qt editors normally scroll with arrows. Keep the selection cursor
// local, even at the ends where a key could otherwise reach the asset viewer.
class TextReader final : public QPlainTextEdit {
  QList<qsizetype> wraps;
 public:
  void display(QString text) {
    // Qt lays out a paragraph as one unit. Bound the work per paragraph
    // even for a megabyte of unbroken text. Only the display gets breaks.
    constexpr int blockSize = 4096;  // Hypothesis in UTF-16 code units.
    wraps.clear();
    text.replace("\r\n","\n").replace('\r','\n').replace('\f','\n');
    QString displayText;
    displayText.reserve(text.size());
    int length = 0;
    for (auto ch : text) {
      if (ch == '\n') length = 0;
      else {
        if (length >= blockSize && !ch.isLowSurrogate()) {
          wraps.append(displayText.size());
          displayText += '\n';
          length = 0;
        }
        ++length;
      }
      displayText += ch;
    }
    setPlainText(displayText);
  }

 protected:
  QMimeData* createMimeDataFromSelection() const override {
    if (wraps.isEmpty()) return QPlainTextEdit::createMimeDataFromSelection();
    const auto cursor = textCursor();
    auto text = cursor.selectedText();
    text.replace(QChar::ParagraphSeparator,'\n');
    for (auto it = wraps.crbegin(); it != wraps.crend(); ++it)
      if (*it >= cursor.selectionStart() && *it < cursor.selectionEnd())
        text.remove(*it - cursor.selectionStart(),1);
    auto* mime = new QMimeData;
    mime->setText(text);
    return mime;
  }

  void keyPressEvent(QKeyEvent* key) override {
    QTextCursor::MoveOperation move;
    switch (key->key()) {
    case Qt::Key_Left: move = key->modifiers() & Qt::ControlModifier ? QTextCursor::WordLeft : QTextCursor::Left; break;
    case Qt::Key_Right: move = key->modifiers() & Qt::ControlModifier ? QTextCursor::WordRight : QTextCursor::Right; break;
    case Qt::Key_Up: move = QTextCursor::Up; break;
    case Qt::Key_Down: move = QTextCursor::Down; break;
    default: return QPlainTextEdit::keyPressEvent(key);
    }
    moveCursor(move, key->modifiers() & Qt::ShiftModifier ? QTextCursor::KeepAnchor : QTextCursor::MoveAnchor);
    key->accept();
  }
};

// Keep DisplayRole unchanged for copying, sorting and file selection.
class FileNameDelegate final : public QStyledItemDelegate {
 public:
  using QStyledItemDelegate::QStyledItemDelegate;
  void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override {
    const bool marked = index.data(Qt::UserRole+2).toBool();
    const bool external = index.data(externalRole).toBool();
    if (!marked && !external) return QStyledItemDelegate::paint(painter,option,index);
    auto opt = option;
    initStyleOption(&opt,index);
    const auto cover = Inspector::tr("Cover");
    const int width = marked ? opt.fontMetrics.horizontalAdvance(cover) + 10 : 0;
    const int symbol = external ? icons::side + 4 : 0;
    // The same text margin as in rows drawn by the style.
    const int margin = opt.widget->style()->pixelMetric(QStyle::PM_FocusFrameHMargin,&opt,opt.widget) + 1;
    const auto available = opt.rect.width() - width - symbol - margin - 8;
    const auto name = opt.fontMetrics.elidedText(opt.text,Qt::ElideMiddle,available);
    opt.text.clear();
    opt.widget->style()->drawControl(QStyle::CE_ItemViewItem,&opt,painter,opt.widget);
    painter->save();
    painter->setClipRect(opt.rect,Qt::IntersectClip);
    painter->setFont(opt.font);
    painter->setPen(opt.state & QStyle::State_Selected ? opt.palette.highlightedText().color()
                                                     : external ? opt.palette.placeholderText().color()
                                                                : opt.palette.text().color());
    painter->drawText(opt.rect.adjusted(margin,0,0,0),Qt::AlignLeft|Qt::AlignVCenter|Qt::TextSingleLine,name);
    const int x = opt.rect.left()+margin+4+opt.fontMetrics.horizontalAdvance(name);
    if (external)
      icons::get(icons::Name::ExternalLink).paint(painter, QRect(x,opt.rect.top(),icons::side,opt.rect.height()));
    if (!marked) {
      painter->restore();
      return;
    }
    QRect badge(x+symbol,opt.rect.top()+1,width,opt.rect.height()-2);
    painter->drawRoundedRect(badge.adjusted(0,0,-1,-1),3,3);
    painter->drawText(badge,Qt::AlignCenter,cover);
    painter->restore();
  }
};

class PreviewSelector final : public QComboBox {
 public:
  explicit PreviewSelector(QWidget* parent) : QComboBox(parent) {
    setSizeAdjustPolicy(AdjustToMinimumContentsLengthWithIcon);
    setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
  }
  int inset() const {
    QStyleOptionComboBox option;
    initStyleOption(&option);
    return width() - style()->subControlRect(QStyle::CC_ComboBox, &option,
                                            QStyle::SC_ComboBoxEditField, this).width() + 4;
  }
  int needed() const {
    return inset() + fontMetrics().horizontalAdvance(QStringLiteral("c…g — ") + position(count()));
  }
  QString position(int n) const { return Inspector::tr("%1 of %2").arg(n).arg(count()); }
  QSize sizeHint() const override {
    auto hint = QComboBox::sizeHint();
    if (stacked) hint.rheight() += fontMetrics().height();
    return hint;
  }
  QSize minimumSizeHint() const override { return sizeHint(); }
  bool stacked = false;
 protected:
  void paintEvent(QPaintEvent*) override {
    QStylePainter painter(this);
    QStyleOptionComboBox opt;
    initStyleOption(&opt);
    painter.drawComplexControl(QStyle::CC_ComboBox,opt);
    if (currentIndex() < 0) return;
    auto rect = style()->subControlRect(QStyle::CC_ComboBox,&opt,QStyle::SC_ComboBoxEditField,this)
                    .adjusted(2,0,-2,0);
    const auto number = position(currentIndex()+1);
    painter.setPen(opt.palette.buttonText().color());
    const int align = Qt::AlignVCenter | Qt::AlignLeft | Qt::TextSingleLine;
    const auto fm = fontMetrics();
    if (stacked) {
      const int h = rect.height()/2;
      painter.drawText(rect.adjusted(0,h,0,0),align,number);
      rect.setHeight(h);
      painter.drawText(rect,align,fm.elidedText(currentText(),Qt::ElideMiddle,rect.width()));
    } else {
      const auto tail = QStringLiteral(" — ") + number;
      painter.drawText(rect,align,fm.elidedText(currentText(),Qt::ElideMiddle,
                                                rect.width()-fm.horizontalAdvance(tail)) + tail);
    }
  }
};

class SelectorLayout final : public QGridLayout {
 public:
  SelectorLayout(QWidget* host, QToolButton* previous, QToolButton* next, PreviewSelector* selector)
      : QGridLayout(host), list(selector) {
    setContentsMargins(0,0,0,0);
    setSpacing(2);
    addWidget(previous,0,0);
    addWidget(next,0,1);
    addWidget(list,0,2);
    setColumnStretch(2,1);
    auto refresh = [this] { invalidate(); };
    connect(list->model(),&QAbstractItemModel::rowsInserted,this,refresh);
    connect(list->model(),&QAbstractItemModel::rowsRemoved,this,refresh);
  }
  void setGeometry(const QRect& r) override {
    const int arrows = itemAtPosition(0,0)->sizeHint().width() + itemAtPosition(0,1)->sizeHint().width() + 4;
    const bool below = r.width() < arrows + list->needed();
    const bool stacked = r.width() < list->needed();
    if (below != wrapped || stacked != list->stacked) {
      wrapped = below;
      list->stacked = stacked;
      removeWidget(list);
      addWidget(list, below ? 1 : 0, below ? 0 : 2, 1, below ? 3 : 1);
      list->updateGeometry();
      parentWidget()->updateGeometry();
    }
    QGridLayout::setGeometry(r);
  }
 private:
  PreviewSelector* list;
  bool wrapped = false;
};

class PreviewHeader final : public QWidget {
 public:
  explicit PreviewHeader(QWidget* parent) : QWidget(parent), row(new QBoxLayout(QBoxLayout::LeftToRight,this)) {
    row->setContentsMargins(0,0,0,0);
    row->setSpacing(8);
  }
  QBoxLayout* row;
 protected:
  bool event(QEvent* e) override {
    if (e->type() == QEvent::Resize || e->type() == QEvent::LayoutRequest || e->type() == QEvent::Show) {
      int needed = 0;
      for (int i=0; i<row->count(); ++i)
        if (auto* w = row->itemAt(i)->widget(); w && !w->isHidden())
          needed += w->sizeHint().width() + (needed ? row->spacing() : 0);
      row->setDirection(width() < needed ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight);
    }
    return QWidget::event(e);
  }
};
}  // namespace

QComboBox* previewSelector(QWidget* parent, QToolButton* previous, QToolButton* next) {
  auto* list = new PreviewSelector(parent);
  new SelectorLayout(parent,previous,next,list);
  return list;
}

void Inspector::syncSensitive() {
  const auto state = catalog->model->pictureState(row);
  if (state == PictureState::clear) revealed = false;
  const bool obscure = state != PictureState::clear && !revealed;
  const bool offer = obscure && state != PictureState::pending;
  if (canvas->obscured != obscure) {
    canvas->obscured = obscure;
    canvas->update();
  }
  pictureShow->setVisible(offer && !canvas->image.isNull());
#ifdef AM_WITH_RENDER3D
  auto* view = modelPanel->view;
  if (view->obscured != obscure) {
    view->obscured = obscure;
    view->update();
  }
  modelShow->setVisible(offer && view->hasFrame());
#endif
}

void Inspector::setup(QWidget* parent) {
  preview = new QWidget(parent);
  auto* layout = new QVBoxLayout(preview);
  layout->setContentsMargins(3, 2, 3, 2);
  canvas = new Canvas(preview);
  canvas->setObjectName("imageCanvas");
  if (owner) canvas->place = parent->isWindow() ? PicturePlace::separate : PicturePlace::viewer;
  if (!owner) canvas->opened = [this] { open(false); };
  canvas->setProperty("empty", true);
  layout->addWidget(canvas, 1);
  textView = new TextReader;
  textView->setObjectName("textReader");
  textView->setAccessibleName(tr("File text"));
  textView->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
  textView->setReadOnly(true);
  textView->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
  textView->setTabChangesFocus(true);
  textView->setWordWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
  textView->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Ignored);
  layout->addWidget(textView,1);
  textView->hide();
  reasonPanel = new QWidget;
  auto* reason = new QVBoxLayout(reasonPanel);
  reason->setContentsMargins(0,0,0,0);
  reason->setSpacing(8);
  reason->addStretch();
  note = plain();
  note->setAlignment(Qt::AlignCenter);
  note->setObjectName("previewReason");
  reason->addWidget(note);
  openFile = new QPushButton(tr("Open"));
  openFile->setObjectName("previewOpen");
  reason->addWidget(openFile,0,Qt::AlignHCenter);
  openFile->setAutoDefault(false);
  connect(openFile,&QPushButton::clicked,this,[this] {
    if (!file.isEmpty()) window->workingCopies->open(this,file);
  });
  reason->addStretch();
  reasonPanel->setAutoFillBackground(true);
  reasonPanel->setBackgroundRole(QPalette::Base);
  layout->addWidget(reasonPanel);
  reasonPanel->hide();
  preview->setFocusPolicy(Qt::StrongFocus);
  preview->setAccessibleName(tr("Preview"));
  imageControls = new QWidget(preview);
  imageControls->setObjectName(owner ? "viewerImages" : "previewImages");
  auto* top = new PreviewHeader(preview);
  previewHeader = top;
  top->setObjectName("previewHeader");
  layout->insertWidget(0,top);
  layout->setSpacing(2);
  modes = new QWidget;
  modes->setObjectName("previewModes");
  auto* tabs = new QHBoxLayout(modes);
  tabs->setContentsMargins(0,0,0,0);
  tabs->setSpacing(0);
  const auto mode = [&](QString id, QString title, QString label) {
    auto* b = new rules::ToggleButton(modes);
    b->setObjectName(id);
    b->setText(title);
    b->setCheckable(true);
    b->setFocusPolicy(Qt::StrongFocus);
    b->setAccessibleName(label);
    b->setToolTip(label);
    tabs->addWidget(b);
    return b;
  };
  two = mode("mode2D",tr("2D"),tr("Show images"));
  three = mode("mode3D",tr("3D"),tr("Show 3D models"));
  textMode = mode("modeText",tr("Text"),tr("Show text files"));
  top->row->addWidget(modes,0,Qt::AlignLeft);
  modes->hide();
  connect(two,&QToolButton::clicked,this,[this] {
    if (activeMode == Mode::picture) return two->setChecked(true);
    const int current = fileIndexById(file);
    if (current >= 0 && activeMode == Mode::model && viewers.at(current).project)
      return showFile(current,true);
    if (pictures->count()) selectPreview(lastImage >= 0 ? lastImage : pictures->itemData(0).toInt());
  });
  connect(textMode,&QToolButton::clicked,this,[this] {
    if (activeMode == Mode::text) return textMode->setChecked(true);
    if (texts->count()) selectPreview(lastText >= 0 ? lastText : texts->itemData(0).toInt());
  });
  textControls = new QWidget(preview);
  textControls->setObjectName("textControls");
  const auto arrow = [&](QWidget* controls, Qt::ArrowType type, const QString& name, int delta) {
    auto* button = new QToolButton(controls);
    button->setArrowType(type);
    button->setToolTip(name);
    button->setAccessibleName(name);
    button->setFocusPolicy(Qt::StrongFocus);
    connect(button, &QToolButton::clicked, this, [this, delta] {
      if (activeMode == Mode::text) stepText(delta);
      else stepPicture(delta);
    });
    return button;
  };
  previousImage = arrow(imageControls,Qt::LeftArrow, tr("Previous image"), -1);
  nextImage = arrow(imageControls,Qt::RightArrow, tr("Next image"), 1);
  pictures = previewSelector(imageControls, previousImage, nextImage);
  pictures->setAccessibleName(tr("Images"));
  pictures->setObjectName("pictures");
  previousText = arrow(textControls,Qt::LeftArrow,tr("Previous text file"),-1);
  nextText = arrow(textControls,Qt::RightArrow,tr("Next text file"),1);
  texts = previewSelector(textControls,previousText,nextText);
  texts->setObjectName("texts");
  texts->setAccessibleName(tr("Text files"));
  connect(texts,&QComboBox::activated,this,[this](int n) { selectPreview(texts->itemData(n).toInt()); });
  textControls->hide();
  layout->addWidget(textControls);
  coverButton = new QPushButton(tr("Set as Cover"));
  coverButton->setObjectName("setCover");
  coverButton->setToolTip(window->options.safe ? tr("Safe mode: library changes are disabled.") :
                                              tr("Choose this image as the asset cover."));
  coverButton->setEnabled(false);
  top->row->addWidget(coverButton,1,Qt::AlignRight);
  top->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
  connect(coverButton, &QPushButton::clicked, this, &Inspector::setCurrentCover);
  connect(window->drafts, &DraftQueue::committed, this, [this](const QString& id, const app::EditDraft& current) {
    nearby.clear();
    thumbs.clear();
    if (data.empty() || get(data, "library_id") != window->libraryId || get(data.at("asset"), "id") != id) return;
    if (current.base.contains("origin")) data["origin"] = current.base.at("origin");
    data["asset"]["metadata"] = current.base.at("metadata");
    data["revision"] = data["asset"]["revision"] = current.batch.revision;
    data["manifest_sha256"] = current.batch.manifest_sha256;
    data["primary_preview"] = current.base.value("primary_preview", Json(nullptr));
  });
  connect(window->drafts, &DraftQueue::changed, this, [this](const QString& id) {
    if (!data.empty() && (id.isEmpty() || id == get(data.at("asset"), "id"))) refreshDraft();
  }, Qt::QueuedConnection);
  imageControls->hide();
  previewHeader->hide();
  projectCaption = plain();
  projectCaption->setObjectName("projectCaption");
  projectCaption->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
  projectCaption->setWordWrap(false);
  projectCaption->hide();
  layout->addWidget(projectCaption);
  layout->addWidget(imageControls);
#ifdef AM_WITH_RENDER3D
  modelPanel = new ModelPanel(preview);
  connect(modelPanel->view, &ModelView::uploadingChanged, catalog->model,
          [list = catalog->model, view = modelPanel->view](bool active) { list->prioritizeView(view, active); });
  connect(modelPanel, &ModelPanel::loadingChanged, catalog->model,
          [list = catalog->model, panel = modelPanel](bool active) { list->prioritizeView(panel, active); });
  connect(modelPanel, &QObject::destroyed, catalog->model,
          [list = catalog->model](QObject* panel) { list->prioritizeView(panel, false); });
  connect(three,&QToolButton::clicked,this,[this] { modelPanel->step(0); });
  top->row->addWidget(modelPanel->actions,1,Qt::AlignRight);
  auto* up = modelPanel->actions->findChild<QToolButton*>("modelUp");
  auto* fit = modelPanel->actions->findChild<QToolButton*>("fitModel");
  QWidget::setTabOrder({preview,two,three,textMode,coverButton,
                        up,fit,modelPanel->view,previousImage,nextImage,pictures,
                        modelPanel->findChild<QToolButton*>("previousModel"),
                        modelPanel->findChild<QToolButton*>("nextModel"),modelPanel->models});
  layout->addWidget(modelPanel, 1);
  layout->addWidget(modelPanel->showModel);
  connect(modelPanel, &ModelPanel::choose, this, &Inspector::selectPreview);
  connect(modelPanel, &ModelPanel::turn, this, [this](QString code) {
    window->fileActions->turn(modelPanel->selection().identity(),code);
  });
  connect(window->fileActions, &FileActions::orientationChanged, this, [this](const QString& key) {
    if (key == modelPanel->selection().identity()) syncAxis(true);
  });
  connect(modelPanel, &ModelPanel::saveAxis, this, [this](bool all) { window->fileActions->saveAxis(this,all); });
  connect(modelPanel, &ModelPanel::firstFrame, this, &Inspector::frameReady);
  if (!owner) connect(modelPanel->view, &ModelView::opened, this, [this] { open(false); });
  connect(modelPanel->view, &ModelView::menuRequested, this, [this](QPoint point) {
    menu(modelPanel->view, point, false);
  });
#endif
  QWidget::setTabOrder({textMode,textView,openFile,previousText,nextText,texts});
  if (!owner) {
    preview->installEventFilter(this);
    for (auto* child : preview->findChildren<QWidget*>()) child->installEventFilter(this);
  }
  auto* panel = new QWidget(parent);
  auto* box = new QVBoxLayout(panel);
  box->setContentsMargins(2, 2, 2, 2);
  filter = new QComboBox;
  filter->setObjectName("fileFilter");
  filter->setAccessibleName(tr("File type"));
  filter->addItem(tr("All"),0);
  filter->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Fixed);
  auto* header = new QHBoxLayout;
  header->addWidget(filter,1);
  copyOptions = new TitleButton(icons::Name::Menu);
  copyOptions->setObjectName("copyOptions");
  copyOptions->setAccessibleName(tr("File options"));
  copyOptions->setToolTip(tr("File options"));
  copyOptions->setAutoRaise(true);
  connect(copyOptions,&QToolButton::clicked,this,&Inspector::checkMenu);
  if (owner) {
    plus = new TitleButton(icons::Name::Plus);
    plus->setObjectName("addFiles");
    plus->setAccessibleName(tr("Add Files…"));
    plus->setFocusPolicy(Qt::StrongFocus);
    connect(plus,&QToolButton::clicked,this,[this] { window->fileActions->start("add",this); });
    header->addWidget(plus);
    header->addWidget(copyOptions);
  }
  box->addLayout(header);
  copyBanner = new QWidget;
  copyBanner->setObjectName("copyBanner");
  copyBanner->setAutoFillBackground(true);
  copyBanner->setBackgroundRole(QPalette::AlternateBase);
  copyBanner->hide();
  box->addWidget(copyBanner);
  files = new FileDrag(this);
  if (!owner) files->installEventFilter(this);  // Viewers already filter application events.
  files->setObjectName("fileList");
  files->setAccessibleName(tr("Files"));
  files->setSelectionMode(QAbstractItemView::ExtendedSelection);
  files->setRootIsDecorated(false);
  files->setTextElideMode(Qt::ElideMiddle);
  files->setHeaderLabels({tr("Name"), tr("Type"), tr("Size"), tr("Status")});
  files->setItemDelegateForColumn(0,new FileNameDelegate(files));
  files->setColumnHidden(1,!owner);
  files->setColumnHidden(3,true);
  files->header()->setSectionResizeMode(3,QHeaderView::ResizeToContents);
  files->sortByColumn(-1, Qt::AscendingOrder);
  files->setSortingEnabled(true);
  files->setMinimumSize(files->fontMetrics().horizontalAdvance(tr("Name")),
                        files->header()->sizeHint().height() + 3 * files->fontMetrics().height() +
                        files->horizontalScrollBar()->sizeHint().height() + 2 * files->frameWidth());
  files->header()->setStretchLastSection(false);
  const auto shortName = owner ? QStringLiteral("c…g") : QStringLiteral("…");
  files->header()->setMinimumSectionSize(files->fontMetrics().horizontalAdvance(tr("Cover")) +
                                         files->fontMetrics().horizontalAdvance(shortName) + 22);
  files->header()->setSectionResizeMode(0, QHeaderView::Stretch);
  for (int i : {1, 2}) files->header()->setSectionResizeMode(i, QHeaderView::ResizeToContents);
  box->addWidget(files, 1);
  connect(filter, &QComboBox::currentIndexChanged, this, &Inspector::filterFiles);
  connect(files,&QTreeWidget::itemSelectionChanged,this,&Inspector::selectionChanged);
  connect(files, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem* item) {
    if (item) showFile(fileIndex(item));
    window->refresh();
  });
  connect(pictures, &QComboBox::activated, this, [this](int n) {
    filter->setCurrentIndex(0);
    files->setCurrentItem(fileItem(pictures->itemData(n).toInt()));
  });
  files->setContextMenuPolicy(Qt::CustomContextMenu);
  connect(files, &QTreeWidget::customContextMenuRequested, this, &Inspector::fileMenu);
  connect(files,&QTreeWidget::itemDoubleClicked,this,[this](QTreeWidgetItem* item) {
    const int i = fileIndex(item);
    if (i < 0) return;
    if (viewers.at(i).primary == Mode::none)
      window->workingCopies->open(this,get(data.at("files")[i],"id"));
  });
  connect(window->workingCopies,&WorkingCopies::refreshed,this,[this] { window->workingCopies->showStatus(this); });
  connect(this,&Inspector::filesReady,this,[this] { window->workingCopies->showStatus(this); });
  auto empty = [this](QVBoxLayout* target) {
    auto* body = new QWidget;
    auto* column = new QVBoxLayout(body);
    column->setContentsMargins(0, 0, 0, 0);
    column->addStretch();
    column->addWidget(plain(tr("No files yet")), 0, Qt::AlignCenter);
    auto* add = new QPushButton(tr("Add Files…"));
    add->setObjectName("emptyAddFiles");
    connect(add, &QPushButton::clicked, this, [this] { window->fileActions->start("add", this); });
    column->addWidget(add, 0, Qt::AlignCenter);
    column->addStretch();
    target->addWidget(body, 1);
    body->hide();
    return body;
  };
  emptyFiles = empty(box);
  auto revealButton = [this](QWidget* surface) {
    auto* overlay = new QGridLayout(surface);
    overlay->setSizeConstraint(QLayout::SetNoConstraint);
    overlay->setContentsMargins(0, 0, 0, 0);
    auto* button = new QPushButton(tr("Show"));
    overlay->addWidget(button, 0, 0, Qt::AlignCenter);
    button->setObjectName("showSensitive");
    button->setAccessibleName(tr("Show pictures of this asset"));
    button->setAutoDefault(false);
    button->hide();
    connect(button, &QPushButton::clicked, this, [this, surface] {
      revealed = true;
      syncSensitive();
      (surface == canvas ? preview : surface)->setFocus();
    });
    return button;
  };
  pictureShow = revealButton(canvas);
#ifdef AM_WITH_RENDER3D
  modelShow = revealButton(modelPanel->view);
  connect(modelPanel->view, &ModelView::rendered, this, &Inspector::syncSensitive);
  connect(modelPanel->view, &ModelView::frameCleared, modelShow, &QWidget::hide);
#endif
  connect(catalog->model, &AssetListModel::picturesReset, this, [this] {
    revealed = false;
    neighbors.request_stop();
    nearby.clear();
    thumbs.clear();
  });
  connect(catalog->model, &AssetListModel::picturesChanged, this, &Inspector::syncSensitive);
  emptyPreview = empty(layout);
  if (owner) window->fileActions->watch(panel, this, {});
  preview->setContextMenuPolicy(Qt::CustomContextMenu);
  connect(preview, &QWidget::customContextMenuRequested, this, [this](QPoint p) { menu(preview, p, false); });
}

void Inspector::menu(QWidget* target, QPoint at, bool title) {
  auto* popup = new QMenu(target);
  popup->setAttribute(Qt::WA_DeleteOnClose);
#ifdef AM_WITH_RENDER3D
  const bool modelActive = !modelPanel->isHidden();
  if (modelActive && modelPanel->view->scene()) {
    modelPanel->view->addViews(popup);
    popup->addMenu(modelPanel->axisMenu);
    popup->addSeparator();
  }
#else
  constexpr bool modelActive = false;
#endif
  if (owner) {
    popup->addAction(icons::command("asset.new_window"), tr("Open in New Window"), this, [this] { owner->showViewer(true, row, file, this); });
    popup->addAction(tr("Close"), screen, &QWidget::close);
  } else {
    auto* fit =
        popup->addAction(tr("Fit / 1:1"), this, [this] { appearance(canvas->background.toStdString(), !canvas->fit); });
    fit->setVisible(!modelActive);
    fit->setCheckable(true);
    fit->setChecked(canvas->fit);
    auto* backgrounds = popup->addMenu(tr("Background"));
    auto* choices = new QActionGroup(backgrounds);
    const QStringList labels{tr("Theme"), tr("Dark"), tr("Light"), tr("Checkerboard")};
    int i = 0;
    for (auto id : {"theme", "dark", "light", "checkerboard"}) {
      auto* action = backgrounds->addAction(labels[i++], this, [this, id] { appearance(id, canvas->fit); });
      action->setCheckable(true);
      choices->addAction(action);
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
#ifdef AM_WITH_RENDER3D
  modelPanel->view->background(canvas->background);
#endif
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
  // A refresh rebuilds the panel. Hiding the field must not save half a note.
  if (auto* note = scroll->findChild<QLineEdit*>("attentionNote"); note && note->isModified()) {
    noteIdentity = note->property("identity").toString();
    noteText = note->text();
    noteCursor = note->cursorPosition();
    note->setModified(false);
  }
  while (auto* item = fields->takeAt(0)) {
    if (auto* widget = item->widget()) {
      widget->hide();
      widget->setParent(nullptr);
      widget->deleteLater();
    }
    delete item;
  }
}
void Inspector::keepNote(const QString& identity, const QString& text) {
  noteIdentity = identity;
  noteText = text;
  const bool shown = row >= 0 && row < catalog->model->rowCount() && catalog->model->row(row).identity() == identity;
  auto* note = scroll ? scroll->findChild<QLineEdit*>("attentionNote") : nullptr;
  if (note && note->property("identity").toString() == identity) {
    note->setText(text);
    note->setModified(true);
  } else if (!shown) {
    return;  // Wait until the asset is shown again.
  }
  noteIdentity.clear();
  noteText.clear();
}
void Inspector::badges(QStringList list, bool alert) {
  if (list.isEmpty()) return;
  auto* line = new Badges(list, alert);
  copyMenu(line, list.join(", "));
  fields->addWidget(line);
}
void Inspector::propertyRow(QVBoxLayout* layout, QString name, QString value, bool mono, bool filename, QString hint) {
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
  // A role follows a theme change. A palette of its own would keep the old color.
  key->setForegroundRole(QPalette::PlaceholderText);
  const auto shown = filename ? visibleName(value) : value;
  auto* v = plain(shown);
  v->setMinimumWidth(v->fontMetrics().horizontalAdvance("00000000"));
  if (mono) v->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
  v->setToolTip(filename ? "<qt>" + shown.toHtmlEscaped() + "</qt>" : value.toHtmlEscaped());
  if (!hint.isEmpty()) v->setToolTip(hint);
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
  if ((owner ? owner : this)->storageReadOnly) return tr("This library is read-only.");
  if (!window->config.writable) return tr("Settings are read-only.");
  return {};
}
bool Inspector::canCover(const QString& id) const {
  if (id.isEmpty() || !canEdit() || (owner ? owner : this)->storageReadOnly) return false;
  for (const auto& f : field(data, "files"))
    if (get(f, "id") == id && get(f, "kind") == "image")
      return singleFileHint().isEmpty() && coverHint(id).isEmpty();
  return false;
}

QString Inspector::coverId() const {
  if (data.empty()) return {};
  auto selected = get(data,"primary_preview");
  if (get(data,"library_id") == catalog->library && window->drafts->changeCount(get(data.at("asset"),"id"))) {
    const auto draft = get(window->drafts->overlay(data),"primary_preview");
    if (fileIndexById(draft) >= 0) selected = draft;
  }
  return selected.isEmpty() ? automaticCover : selected;
}

QStringList Inspector::selectedFiles() const {
  QStringList ids;
  for (int i = 0; i < files->topLevelItemCount(); ++i) {
    auto* item = files->topLevelItem(i);
    if (!item->isHidden() && item->isSelected()) ids << item->data(0,Qt::UserRole+1).toString();
  }
  return ids;
}

QString Inspector::singleFileHint() const {
  const auto selected = files->selectedItems();
  if (selected.size() > 1) return tr("Select only one file.");
  if (selected.isEmpty() || selected.first() != files->currentItem() || selected.first()->isHidden())
    return tr("Select a file.");
  return {};
}

void Inspector::selectionChanged() {
  if (restoringFiles || !files->topLevelItemCount() || data.empty() || row < 0 || window->closed) return;
  if (!reasonPanel->isHidden() && !openFile->isHidden()) showReason(note->text(),true);
  syncCover();
  window->refresh();
}

void Inspector::filterFiles() {
  const int group = filter->currentData().toInt();
  QTreeWidgetItem *first = nullptr, *selected = nullptr;
  {
    QSignalBlocker block(files);
    for (int i = 0; i < files->topLevelItemCount(); ++i) {
      auto* item = files->topLevelItem(i);
      bool hide = group && item->data(0,Qt::UserRole).toInt() != group;
      if (hide) item->setSelected(false);
      item->setHidden(hide);
      if (!hide && !first) first = item;
      if (!hide && !selected && item->isSelected()) selected = item;
    }
  }
  if (restoringFiles) return;
  if (auto* current = files->currentItem(); current && current->isHidden()) {
    if (selected) files->setCurrentItem(selected,0,QItemSelectionModel::NoUpdate);
    else files->setCurrentItem(first);
  }
  selectionChanged();
}

QString Inspector::coverHint(const QString& id) const {
  // Before the initial preview resolves, there may be rows but no current
  // file yet. Keep the asset-level reason (e.g. Trash) during that interval.
  if (files->currentItem() || !files->selectedItems().isEmpty())
    if (auto hint = singleFileHint(); !hint.isEmpty()) return hint;
  if (auto hint = editHint(); !hint.isEmpty()) return hint;
  if (!files->currentItem() && files->topLevelItemCount() && !resolvingCover) return singleFileHint();
  const auto selected = coverId();
  if (selected.isEmpty() && resolvingCover) return tr("Checking the cover…");
  if (!selected.isEmpty() && selected == (id.isEmpty() ? file : id))
    return tr("This image is already the cover");
  return {};
}

void Inspector::refreshFiles() {
  const bool current = row >= 0 && !data.empty() && row < catalog->model->rowCount();
  if (plus) plus->setVisible(current);
  copyOptions->setVisible(current);
  window->workingCopies->showStatus(this);
  const auto whyDisabled = window->fileActions->reason(this);
#ifdef AM_WITH_RENDER3D
  if (current && modelPanel && !modelPanel->isHidden()) syncAxis();
#endif
  for (auto* button : {static_cast<QAbstractButton*>(plus),
                       static_cast<QAbstractButton*>(emptyFiles->findChild<QPushButton*>()),
                       static_cast<QAbstractButton*>(emptyPreview->findChild<QPushButton*>())}) {
    if (!button) continue;
    button->setEnabled(whyDisabled.isEmpty());
    button->setToolTip(whyDisabled.isEmpty() ? tr("Add Files…") : whyDisabled);
    button->setAccessibleDescription(whyDisabled);
  }
}

void Inspector::checkMenu() {
  auto* popup = new QMenu(copyOptions);
  popup->setObjectName("copyMenu");
  popup->setAttribute(Qt::WA_DeleteOnClose);
  auto* check = popup->addAction(tr("Check Now"),this,[this] { window->workingCopies->check(this); });
  check->setEnabled(window->workingCopies->available(this,false));
  check->setShortcut(window->actions.at("asset.check_copy")->shortcut());
  popup->popup(copyOptions->mapToGlobal(QPoint(0,copyOptions->height())));
}

void Inspector::fileMenu(QPoint pos) {
  auto* item = files->itemAt(pos);
  if (data.empty()) return;
  auto* popup = new QMenu(files);
  popup->setObjectName("fileMenu");
  popup->setAttribute(Qt::WA_DeleteOnClose);
  popup->setToolTipsVisible(true);
  QString chosen;
  const auto asset = get(data.at("asset"), "id");
  if (item) {
    const auto& f = data.at("files").at(fileIndex(item));
    chosen = get(f, "id");
    if (!item->isSelected()) files->setCurrentItem(item,0,QItemSelectionModel::ClearAndSelect|QItemSelectionModel::Rows);
    window->workingCopies->menu(this,popup,chosen);
    popup->addSeparator();
    if (get(f, "kind") == "image") {
      auto* action = popup->addAction(tr("Set as Cover"), this, [this, chosen] { setCover(chosen); });
      action->setEnabled(canCover(chosen));
      action->setToolTip(coverHint(chosen));
      popup->addSeparator();
    }
    popup->addAction(icons::get(icons::Name::Copy), tr("Copy Name"), [v = get(f, "original_name")] { QApplication::clipboard()->setText(v); });
    popup->addAction(icons::get(icons::Name::Copy), tr("Copy Path"), [v = get(f, "original_path")] { QApplication::clipboard()->setText(v); });
    popup->addAction(icons::get(icons::Name::Copy), tr("Copy SHA-256"), [v = get(f, "sha256")] { QApplication::clipboard()->setText(v); });
    popup->addSeparator();
  }
  const auto single = singleFileHint();
  if (!single.isEmpty())
    for (auto* action : popup->actions()) {
      action->setEnabled(false);
      action->setToolTip(single);
    }
  const auto add = [&](const char* id, QString operation) {
    auto* action = popup->addAction(icons::command(id), window->actions.at(id)->text(), this, [this, asset, chosen, operation] {
      if (!data.empty() && asset == get(data.at("asset"), "id")) window->fileActions->start(operation, this, chosen);
    });
    action->setObjectName(id);
    const auto hint = operation != "add" && !single.isEmpty() ? single : window->fileActions->reason(this);
    action->setEnabled(hint.isEmpty());
    action->setToolTip(hint);
  };
  add("asset.add_files", "add");
  if (item) {
    add("asset.replace_file", "replace");
    add("asset.remove_file", "remove");
  }
  connect(this, &Inspector::filesReady, popup, &QMenu::close);
  popup->popup(files->viewport()->mapToGlobal(pos));
}

void Inspector::syncCover() {
  const auto chosen = coverId();
  if (files->property("markedCover").toString() != chosen) {
    files->setProperty("markedCover",chosen);
    for (int i=0; i<files->topLevelItemCount(); ++i) {
      auto* item = files->topLevelItem(i);
      const bool marked = !chosen.isEmpty() && item->data(0,Qt::UserRole+1).toString() == chosen;
      if (item->data(0,Qt::UserRole+2).toBool() == marked) continue;
      item->setData(0,Qt::UserRole+2,marked);
      item->setData(0,Qt::AccessibleTextRole,marked ? tr("%1 — Cover").arg(item->text(0)) : item->text(0));
    }
  }
  const int current = fileIndexById(file);
  const bool project = current >= 0 && current < viewers.size() && viewers.at(current).project;
  coverButton->setVisible(!imageControls->isHidden() && !project);
  previewHeader->setVisible(!imageControls->isHidden() || !modes->isHidden() || activeMode == Mode::model);
  const bool enabled = canCover(file);
  refreshFiles();
  const auto hint = coverHint();
  coverButton->setToolTip(hint.isEmpty() ? tr("Choose this image as the asset cover.") : hint);
  coverButton->setAccessibleDescription(hint);
  if (detailsCover) detailsCover->setToolTip(coverButton->toolTip());
  coverButton->setEnabled(enabled);
  if (detailsCover) {
    detailsCover->setEnabled(enabled);
    detailsCover->setHidden(project);
  }
#ifdef AM_WITH_RENDER3D
  if (detailsCover) detailsCover->setHidden(project || !modelPanel->isHidden());
  if (!owner && window->actions.contains("asset.set_cover"))
    window->actions.at("asset.set_cover")->setVisible(modelPanel->isHidden());
#endif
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
  if (title.isEmpty()) title = tr("Untitled asset");
  const auto& a = catalog->model->row(row);
  setHeading(title);
  render(doc);
  syncEditor(a.library == catalog->library ? doc : J{});
  syncCover();
}

QString Inspector::originalName(const QString& id) const {
  for (const auto& item : field(data, "files"))
    if (get(item, "id") == id) return visibleName(get(item, "original_name"));
  return {};
}

namespace {
QStringList readableValues(const J& value) {
  if (value.is_primitive()) return value.is_null() ? QStringList{} : QStringList{str(value)};
  QStringList parts;
  for (const auto& item : value) parts.append(readableValues(item));
  return parts;
}
}  // namespace

QString suggestionBasis(const QString& raw) {
  const auto basis = J::parse(raw.toStdString(), nullptr, false);
  if (basis.is_discarded()) return raw.trimmed();
  if (basis.is_null() || basis.empty()) return {};
  if (basis.is_primitive()) return str(basis).trimmed();
  const QMap<QString, QString> methods{
      {"user_input", Inspector::tr("User input")},
      {"file_metadata", Inspector::tr("File metadata")},
      {"document_extraction", Inspector::tr("Extracted from a document")},
      {"filename_inference", Inspector::tr("File name")},
      {"directory_inference", Inspector::tr("Folder name")},
      {"content_analysis", Inspector::tr("Content analysis")},
      {"geometric_measurement", Inspector::tr("Geometric measurement")},
      {"external_metadata", Inspector::tr("External metadata")},
      {"ai_inference", Inspector::tr("AI inference")},
      {"imported_metadata", Inspector::tr("Imported metadata")},
      {"unknown", Inspector::tr("Unknown method")}};
  const QMap<QString, QString> evidence{
      {"note", Inspector::tr("Note")},
      {"sha256", Inspector::tr("SHA-256")},
      {"file_id", Inspector::tr("File")},
      {"source_id", Inspector::tr("Source")},
      {"source_entry_id", Inspector::tr("Source entry")},
      {"input_object_id", Inspector::tr("Input object")}};
  QStringList lines;
  auto other = [&](const J& value) {
    const auto parts = readableValues(value);
    lines << (parts.isEmpty() ? Inspector::tr("Other evidence") :
             Inspector::tr("Other evidence · %1").arg(parts.join(", ")));
  };
  for (const auto& [key, value] : basis.items()) {
    if (key == "method" && value.is_string() && methods.contains(str(value))) lines.prepend(methods.value(str(value)));
    else if (key == "evidence" && value.is_array()) {
      for (const auto& entry : value) {
        if (!entry.is_object()) { other(entry); continue; }
        for (const auto& [kind, detail] : entry.items()) {
          const auto name = evidence.value(QString::fromStdString(kind));
          if (kind == "source_id") lines << name;
          else if (name.isEmpty() || !detail.is_string()) other(detail);
          else lines << name + " · " + str(detail);
        }
      }
    } else other(value);
  }
  return lines.join(" · ");
}

namespace {
class SuggestionRow final : public QWidget {
public:
  QBoxLayout* line = new QHBoxLayout(this);
  QLabel* value = nullptr;
  QHBoxLayout* actions = new QHBoxLayout;
  void resizeEvent(QResizeEvent* event) override {
    const int needed = value->fontMetrics().horizontalAdvance(value->text()) + actions->sizeHint().width() + line->spacing();
    line->setDirection(width() < needed ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight);
    QWidget::resizeEvent(event);
  }
};
}  // namespace

void Inspector::suggestions(QVBoxLayout* box, const Json& doc, bool compact) {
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
  if (!compact || items.size() > 1) {
    auto* all = new QHBoxLayout;
    box->addLayout(all);
    const bool supported = std::any_of(items.begin(), items.end(), [](const auto& item) { return item.value("problem", "").empty(); });
    if (supported || compact) {
      auto* confirm = button(all, "confirmAll", tr("Confirm All"), "confirm", items);
      if (!supported) {
        confirm->setEnabled(false);
        confirm->setToolTip(tr("None of these suggestions can be confirmed."));
        confirm->setAccessibleDescription(confirm->toolTip());
      }
    }
    button(all, "dismissAll", tr("Dismiss All"), "dismiss", items);
    if (compact) all->addStretch();
  }
  for (const auto& s : items) {
    auto target = get(field(s, "target"), "field");
    const auto fieldId = get(field(s, "target"), "field_id");
    if (target.isEmpty() && !fieldId.isEmpty()) {
      for (const auto& def : field(doc, "field_definitions"))
        if (get(def, "id") == fieldId) target = get(def, "name");
      if (target.isEmpty()) target = tr("Custom field");
    }
    if (target.isEmpty()) target = tr("Value");
    if (compact && get(s, "owner_scope") == "file") {
      const auto ownerFile = originalName(get(s, "owner_id"));
      target.prepend((ownerFile.isEmpty() ? tr("File") : ownerFile) + " · ");
    } else if (get(s, "owner_scope") != "asset") target.prepend(get(s, "owner_scope") + " " + get(s, "owner_id") + " · ");
    const auto& proposed = field(s, "value");
    const auto value = readableValues(proposed).join(", ");
    if (compact) {
      if (target == "tags") target = tr("Tag");
      else if (target == "categories") target = tr("Category");
      else if (!target.isEmpty()) target[0] = target[0].toUpper();
    }
    auto title = tr("? Suggested %1 · %2").arg(target, value);
    auto* label = plain(title);
    auto basis = tr("%1 %2").arg(get(s, "handler"), get(s, "handler_version")).trimmed();
    const auto description = suggestionBasis(get(s, "basis"));
    if (!description.isEmpty()) basis += tr(" · Basis · %1").arg(description);
    bool known = false;
    const auto confidence = get(s, "confidence").toDouble(&known);
    const auto percent = known ? tr("%1 %").arg(QLocale().toString(100 * confidence, 'g', 6)) : QString();
    if (known) basis += tr(" · Confidence %1").arg(compact ? percent : get(s, "confidence"));
    auto* line = new QHBoxLayout;
    if (compact) {
      auto* strip = new SuggestionRow;
      strip->line->setContentsMargins(0, 0, 0, 0);
      strip->value = label;
      strip->line->addWidget(label, 1);
      strip->line->addLayout(strip->actions);
      strip->actions->addLayout(line);
      strip->actions->addStretch();
      label->setText(target + " · " + value + (known ? " · " + percent : QString()));
      label->setToolTip(plainTip(basis));
      label->setAccessibleDescription(basis);
      title += " · " + basis;
      box->addWidget(strip);
    } else {
      label->setToolTip(plainTip(fieldId));
      box->addWidget(label);
      box->addWidget(plain(basis));
      box->addLayout(line);
    }
    auto state = a.library == catalog->library ? window->drafts->decision(a.id, s.at("snapshot")) : QString{};
    if (!state.isEmpty()) box->addWidget(plain(state));
    auto rows = Json::array({s});
    const auto problem = s.value("problem", "");
    if (problem.empty()) {
      button(line, "confirmSuggestion", tr("Confirm"), "confirm", rows)->setAccessibleDescription(title);
    }
    auto* dismiss = button(line, "dismissSuggestion", tr("Dismiss"), "dismiss", rows);
    dismiss->setAccessibleDescription(title);
    if (problem.empty() && compact) {
      auto* more = new QPushButton(tr("More"));
      more->setObjectName("suggestionMore");
      more->setAccessibleDescription(title);
      more->setEnabled(enabled);
      if (!enabled) more->setToolTip(editHint());
      auto* menu = new QMenu(more);
      menu->setObjectName("suggestionMenu");
      auto* reject = menu->addAction(tr("Record Rejection"));
      reject->setObjectName("rejectSuggestion");
      connect(reject, &QAction::triggered, this, [this, rows] { window->drafts->review(data, rows, "reject"); });
      more->setMenu(menu);
      line->addWidget(more);
    } else if (problem.empty()) {
      button(box, "rejectSuggestion", tr("Record Rejection"), "reject", rows)->setAccessibleDescription(title);
    }
    if (!problem.empty()) {
      auto reason = guiMessage(problem);
      if (!compact) label->setToolTip(reason);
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
  const auto rows = details(doc);
  for (const auto& entry : rows) if (entry.key == "title") {
    if (editing == entry.key) dockInput = fieldEditor(fields, entry, true);
    else readRow(fields, entry);
  }
  badges(states(a), true);
  auto* edit = new QPushButton(tr("Edit Details…"));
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
  fields->addWidget(edit, 0, Qt::AlignLeft);
  if (a.marked) {
    auto* attentionInput = new QLineEdit(a.note);
    attentionInput->setObjectName("attentionNote");
    attentionInput->setPlaceholderText(tr("Attention Note…"));
    attentionInput->setAccessibleName(tr("Attention Note…"));
    attentionInput->setReadOnly(foreign || !window->drafts->editable() || !window->jobsWindow->writable() ||
                                window->attentionWrite.has_value());
    attentionInput->setProperty("savedNote", a.note);
    attentionInput->setProperty("identity", a.identity());
    attentionInput->installEventFilter(this);
    auto* label = plain(tr("Marked for attention"));
    label->setBuddy(attentionInput);
    fields->addWidget(label);
    fields->addWidget(attentionInput);
    connect(attentionInput, &QLineEdit::editingFinished, this, [this, attentionInput, id = a.id, library = a.library] {
      if (!attentionInput->isModified() || attentionInput->isReadOnly()) return;
      const auto input = attentionInput->text();
      const auto saved = attentionInput->property("savedNote").toString();
      // The model and the editor show only committed personal data. A failed
      // write returns the typed text through keepNote.
      attentionInput->setText(saved);
      if (input != saved && library == window->libraryId) window->changeAttention(true, id, input);
    });
  }
  if (noteIdentity == a.identity()) keepNote(noteIdentity, noteText);
  auto original = [this](const QString& id) { return originalName(id); };
  if (!foreign && a.edit != AssetRow::Clean) {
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
  QList<Detail> missing;
  auto addRows = [&](QVBoxLayout* box, const QString& sectionId) {
    for (const auto& entry : rows) {
      if (entry.key == "title" || entry.section != sectionId) continue;
      if (editing == entry.key) dockInput = fieldEditor(box, entry, true);
      else if (sectionId.isEmpty() || !entry.missing() || entry.changed()) readRow(box, entry);
      else if (entry.supported()) missing.append(entry);
    }
  };
  auto* main = new QWidget;
  main->setObjectName("classificationEditor");
  auto* top = new QVBoxLayout(main);
  top->setContentsMargins(0, 0, 0, 0);
  top->setSpacing(2);
  addRows(top, {});
  fields->addWidget(main);
  badges(a.formats.split(", ", Qt::SkipEmptyParts));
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
    propertyRow(box, tr("Size"), a.sizeText(), false, false, a.bytes.isEmpty() ? QString() : tr("%1 bytes").arg(a.bytes));
    propertyRow(box, tr("Added"), localTime(a.created), false, false, localTime(a.created, true));
    const auto modified = get(asset, "modified_at");
    propertyRow(box, tr("Modified"), localTime(modified), false, false, localTime(modified, true));
    addRows(box, "properties");
    box->setProperty("rows", {});
    propertyRow(box, tr("Revision"), get(asset, "revision"));
    auto* copy = new QPushButton(tr("Copy ID"));
    copy->setToolTip(a.id);
    connect(copy, &QPushButton::clicked, this, [id = a.id] { QApplication::clipboard()->setText(id); });
    box->addWidget(copy);
    propertyRow(box, tr("Status"), get(doc, "health_detail"));
  });
  section("authors", tr("Authors && License"), [&](auto* box) {
    addRows(box, "authors");
    const auto& publisher = field(m, "publisher");
    propertyRow(box, tr("Publisher"), get(publisher, "name"));
    propertyRow(box, tr("URL"), get(publisher, "url"));
  });
  section("links", tr("Links"), [&](auto* box) { addRows(box, "links"); });
  section("sources", tr("Sources"), [&](auto* box) {
    const auto& sources = field(field(doc, "origin"), "sources");
    if (sources.empty()) return;
    box->parentWidget()->setObjectName("sourceDetails");
    if (sources != field(field(data, "origin"), "sources")) box->addWidget(plain(tr("Not written")));
    for (const auto& source : sources) {
      auto caption = sourceKind(get(source, "kind"));
      const auto name = get(source, "name");
      const auto url = get(source, "url");
      if (!name.isEmpty() || !url.isEmpty()) caption += " · " + (name.isEmpty() ? addressText(url) : name);
      box->addWidget(plain(caption));
      if (am::repository::unconfirmed_source(am::metadata::Json(source)))
        box->addWidget(plain(tr("From folder name · not confirmed")));
      if (!url.isEmpty()) showAddress(box, tr("Open Link"), url);
    }
  });
  section("fields", tr("Custom Fields"), [&](auto* box) { addRows(box, "fields"); });
  section("origin", tr("Origin"), [&](auto* box) {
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
  section("missing", tr("Not Filled In (%1)").arg(missing.size()), [&](auto* box) {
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
    if (auto* next = scroll->findChild<QWidget*>(focused)) {
      next->setFocus();
      if (auto* note = qobject_cast<QLineEdit*>(next); note && focused == "attentionNote" && noteCursor >= 0)
        note->setCursorPosition(noteCursor);
    }
  noteCursor = -1;
  scroll->verticalScrollBar()->setValue(offset);
  if (a.library != catalog->library) return;
  const auto changes = window->drafts->changeCount(a.id);
  if (!changes) return;
  auto* count = plain(tr("%1 unwritten changes").arg(changes));
  count->setObjectName("changeCount");
  fields->addWidget(count);
  auto* write = new QPushButton(tr("Write Changes"));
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
        if (complete) {
          auto* summary = plain(tr("Size: %1").arg(dataSizeText(double(size))));
          summary->setToolTip(tr("%1 bytes").arg(QLocale().toString(size)));
          fields->addWidget(summary);
        }
        emit detailsReady();
      });
}
void Inspector::showPanels(bool selected) {
  for (auto* pages : panels) pages->setCurrentIndex(selected ? 1 : 0);
}
void Inspector::reset() {
  revealed = false;
#ifdef AM_WITH_RENDER3D
  if (catalog->job == Catalog::Restore && modelPanel->view->scene() && !modelPanel->isHidden())
    modelPanel->remember();
#endif
  cancel();
  if (viewer) viewer->close();
  if (separate) separate->close();
  // Keep the live form while the catalog looks up the selected IDs again.
  // No row number or cached detail from the old ordering remains usable.
  if (catalog->job == Catalog::Restore) {
    if (row >= 0 && !data.empty()) {
      restoreAsset = get(data, "library_id") + "/" + get(data.at("asset"), "id");
      restoreFile = file;
    }
    // Never offer decisions on stale counts while the new query is pending.
    if (mixed && !restoreMixed) {
      restoreMixed = rememberInputs();
      clearFields();
    }
    row = -1;
    if (catalog->model->filteringPictures()) {
      syncSensitive();
      syncEditor({});
    }
    nearby.clear();
    thumbs.clear();
    return;
  }
  clearSelection();
  showPanels(false);
}
void Inspector::clearSelection() {
  revealed = false;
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
  canvas->show();
  syncCover();
  canvas->setProperty("empty", true);
  clearFields();
  copyBanner->hide();
  resetPreview();
  files->clear();
  emptyPreview->hide();
  emptyFiles->hide();
  files->show();
  filter->show();
  filter->setCurrentIndex(0);
  pictures->clear();
  imageControls->hide();
  previewHeader->hide();
  note->clear();
  reasonPanel->hide();
  canvas->image = {};
  syncSensitive();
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
    const auto keep = restoreAsset == catalog->model->row(current).identity() ? restoreFile : QString{};
    restoreAsset.clear();
    load(current, keep);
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
    showReason(heading->text(),false);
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
  showReason(error,false);
  if (fields) fields->addWidget(plain(error));
}
void Inspector::load(int i, QString selected, Inspector* source) {
  if (i < 0 || i >= catalog->model->rowCount()) return;
  cancel();
  canvas->show();
#ifdef AM_WITH_RENDER3D
  if (source) modelPanel->inherit(*source->modelPanel);
#else
  Q_UNUSED(source);
#endif
  reads = std::stop_source{};
  neighbors = std::stop_source{};
  if (row != i) revealed = source && source->row == i && source->revealed;
  row = i;
  if (catalog->model->filteringPictures()) catalog->viewportTimer.start();
  canvas->setProperty("empty", false);
  automaticCover = source ? source->automaticCover : QString();
  resolvingCover = false;
  file = selected;
  emptyPreview->hide();
  emptyFiles->hide();
  filter->show();
  files->show();
  waiting = false;
  canvas->image = thumbs.value(i);
  syncSensitive();
  canvas->painted = {};
  if (!canvas->image.isNull()) canvas->painted = [this] { emit frameReady(); };
  canvas->update();
  copyBanner->hide();
  resetPreview();
  if (source) {
    inheritPicture = source->activeMode == Mode::picture;
    lastImage = source->lastImage;
    lastText = source->lastText;
  }
  const bool sameAsset = !data.empty() && get(data,"library_id") == catalog->model->row(i).library &&
                         get(data.at("asset"),"id") == catalog->model->row(i).id;
  if (source || !sameAsset || files->topLevelItemCount()) {
    restoringFiles = source || sameAsset;
    restoreFiles = source ? source->selectedFiles() : sameAsset ? selectedFiles() : QStringList{};
  }
  inheritedFilter = source ? source->filter->currentData().toInt() : -1;
  files->clear();
  files->setProperty("markedCover",QString());
  if (data.empty() || get(data,"library_id") != catalog->model->row(i).library ||
      get(data.at("asset"),"id") != catalog->model->row(i).id)
    filter->setCurrentIndex(0);
  pictures->clear();
  imageControls->hide();
  previewHeader->hide();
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
  reasonPanel->hide();
  setHeading(a.title);
  if (owner) updateNavigation();
  if (fields && !same) {
    badges(states(a), true);
    badges(a.formats.split(", ", Qt::SkipEmptyParts));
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
namespace {
class FileItem final : public QTreeWidgetItem {
 public:
  using QTreeWidgetItem::QTreeWidgetItem;
  bool operator<(const QTreeWidgetItem& other) const override {
    if (treeWidget()->sortColumn() == 2)
      return data(2, Qt::UserRole).toULongLong() < other.data(2, Qt::UserRole).toULongLong();
    return QTreeWidgetItem::operator<(other);
  }
};
}

// Picture navigation follows the document order even when Files is sorted.
int Inspector::fileIndex(const QTreeWidgetItem* item) const {
  if (!item) return -1;
  const auto id = item->data(0, Qt::UserRole + 1).toString();
  int index = 0;
  for (const auto& entry : field(data, "files")) {
    if (get(entry, "id") == id) return index;
    ++index;
  }
  return -1;
}
QTreeWidgetItem* Inspector::fileItem(int index) const {
  const auto id = get(data.at("files").at(index), "id");
  for (int i = 0; i < files->topLevelItemCount(); ++i) {
    auto* item = files->topLevelItem(i);
    if (item->data(0, Qt::UserRole + 1).toString() == id) return item;
  }
  return nullptr;
}
Inspector::Viewers Inspector::viewersFor(const Json& f) {
  // Catalog types take precedence over a misleading extension. Some old
  // manifests have neither a registered type nor a recognizable storage name.
  auto type = get(f,"display_type");
  if (type.isEmpty()) {
    const auto name = get(f,"original_name");
    if (name.compare("README",Qt::CaseInsensitive) == 0 || name.compare("LICENSE",Qt::CaseInsensitive) == 0 ||
        name.compare("COPYING",Qt::CaseInsensitive) == 0) return {Mode::text,{Mode::text}};
    type = QFileInfo(name).suffix().toLower();
    if (type == "3mf" && !get(f,"storage_path").startsWith("content/")) return {Mode::none,{}};
  }
  static const QHash<QString,Viewers> table = [] {
    QHash<QString,Viewers> result;
    for (const auto* suffix : {"png","jpeg","jpg","jpe","bmp","gif","webp","tga"}) {
      result.insert(suffix,{Mode::picture,{Mode::picture}});
      result.insert(QStringLiteral("image.") + suffix,{Mode::picture,{Mode::picture}});
    }
#ifdef AM_PROJECT_PICTURES
    for (const auto* suffix : {"lys","slice.lys","blend","blend1","project.blend","gcode","slice.gcode"})
      result.insert(suffix,{Mode::picture,{Mode::picture},true});
#ifdef AM_WITH_RENDER3D
    for (const auto* suffix : {"3mf","mesh.3mf","project.3mf"})
      result.insert(suffix,{Mode::model,{Mode::model,Mode::picture},true});
#endif
#endif
    for (const auto* suffix : {"txt","md","doc.txt","doc.md"})
      result.insert(suffix,{Mode::text,{Mode::text}});
    return result;
  }();
  // A specific row may offer additional views for a supported model type.
  if (const auto it = table.constFind(type); it != table.cend()) return it.value();
#ifdef AM_WITH_RENDER3D
  if (Session::supports_model(type.toStdString())) return {Mode::model,{Mode::model}};
#endif
  return {Mode::none,{}};
}

void Inspector::markViewer(int i, QTreeWidgetItem* item) {
  const auto& f = data.at("files")[i];
  const bool external = viewers.at(i).primary == Mode::none;
  QString hint;
  if (external) {
    hint = window->options.safe ? tr("No built-in viewer. Opening files is disabled in safe mode.") :
           programs::blocked(get(f,"original_name")) ? tr("No built-in viewer. This file type cannot be opened safely. Use Export instead.") :
           tr("No built-in viewer. Double-click to open it in another application.");
  }
  item->setData(0,externalRole,external);
  item->setData(0,Qt::AccessibleDescriptionRole,hint);
  item->setToolTip(0,pathTip(f,hint));
}

void Inspector::registerCover(const QString& id) {
  automaticCover = id;
  const int i = fileIndexById(id);
  if (i < 0 || viewers.at(i).primary != Mode::none || !get(data.at("files")[i],"display_type").isEmpty()) return;
  // A legacy untyped image can be identified by the catalog's cover lookup.
  viewers[i] = {Mode::picture,{Mode::picture}};
  auto* item = fileItem(i);
  markViewer(i,item);
  pictures->insertItem(picturePosition(i),item->text(0),i);
  if (file == id) showFile(i);
  else syncPictures();
}

void Inspector::resetPreview() {
  viewers.clear();
  projectCaption->hide();
  projectIndex = -1;
  inheritPicture = false;
  lastImage = lastText = -1;
  activeMode = Mode::none;
  textView->hide();
  textView->clear();
  texts->clear();
  textControls->hide();
  modes->hide();
  reasonPanel->hide();
}

void Inspector::showReason(QString message, bool offerOpen) {
  note->setText(message);
  openFile->setVisible(offerOpen);
  const auto single = singleFileHint();
  openFile->setEnabled(!window->options.safe && single.isEmpty());
  const auto index = fileIndexById(file);
  const bool denied = offerOpen && index >= 0 && programs::blocked(get(data.at("files")[index],"original_name"));
  openFile->setToolTip(!single.isEmpty() ? single : window->options.safe ? tr("Opening files is disabled in safe mode.") :
                       denied ? tr("This file type cannot be opened safely. Use Export instead.") :
                                tr("Open in another application"));
  reasonPanel->show();
}

void Inspector::populate(Json doc) {
  doc["library_id"] = catalog->model->row(row).library.toStdString();
#ifdef AM_WITH_RENDER3D
  namespace axis = am::model_axis;
  bool compatible = true;
  for (const auto& def : field(doc,"field_definitions"))
    if (def.at("id") == axis::field_id) compatible = axis::compatible(def);
  for (auto& f : doc.at("files")) {
    if (!Session::supports_model(f.at("display_type").get_ref<const std::string&>())) continue;
    const auto raw = compatible ? axis::value(f) : std::nullopt;
    const auto saved = axis::resolve(compatible,raw);
    f["up_axis"] = saved.effective;
    if (raw) f["saved_axis"] = *raw;
    f["axis_warning"] = saved.warning;
  }
#endif
  data = std::move(doc);
  const bool restore = std::exchange(restoringFiles,true);
  const int selectedKind = inheritedFilter >= 0 ? inheritedFilter : filter->currentData().toInt();
  int counts[4]{};
  bool legacy = false;
  if (!owner && files->sortColumn()==1) files->sortByColumn(-1,Qt::AscendingOrder);
#ifdef AM_WITH_RENDER3D
  auto preferred = am::geometry::ModelFormat::unsupported;
  int initial = -1;
  bool inherited = false;
#endif
  int i = 0;
  for (auto& f : field(data, "files")) {
    auto kind = get(f, "kind");
    const auto name = visibleName(get(f, "original_name"));
    const auto bytes = get(f, "size_bytes").toULongLong();
    auto* item = new FileItem(files, {name, get(f, "display_type").toUpper(), dataSizeText(double(bytes))});
    item->setData(0, Qt::UserRole + 1, get(f, "id"));
    item->setData(2, Qt::UserRole, bytes);
    item->setToolTip(2, tr("%1 bytes").arg(QLocale().toString(bytes)));
    viewers.append(viewersFor(f));
    if (!automaticCover.isEmpty() && automaticCover == get(f,"id") && get(f,"display_type").isEmpty() &&
        viewers.last().primary == Mode::none) viewers.last() = {Mode::picture,{Mode::picture}};
    markViewer(i,item);
    legacy |= viewers.last().primary == Mode::none && get(f,"display_type").isEmpty();
    const int group = kind == "model" ? 1 : kind == "image" ? 2 : 3;
    ++counts[group];
    item->setData(0, Qt::UserRole, group);
    const auto& choices = viewers.last().modes;
    if (!viewers.last().project && choices.contains(Mode::picture)) pictures->addItem(name,i);
    if (choices.contains(Mode::text)) texts->addItem(name,i);
#ifdef AM_WITH_RENDER3D
    const auto format = am::geometry::model_format(f.at("display_type").get_ref<const std::string&>());
    if (choices.contains(Mode::model)) {
      // Keep navigation in manifest order. Choose the first file of the
      // preferred format only when the viewer has no previous selection.
      const auto id = get(f, "id");
      if (format < preferred) {
        preferred = format;
        initial = modelPanel->models->count();
      }
      if (id == modelPanel->selection().file) inherited = true;
      modelPanel->addModel(name, i, id);
    }
#endif
    ++i;
  }
#ifdef AM_WITH_RENDER3D
  if (!inherited && initial >= 0) modelPanel->models->setCurrentIndex(initial);
#endif
  {
    QSignalBlocker blocker(filter);
    filter->clear();
    const QLocale locale;
    filter->addItem(i==1 ? tr("All — 1 file") : tr("All — %1 files").arg(locale.toString(i)),0);
    const QString labels[]{QString(),tr("Models — %1"),tr("Images — %1"),tr("Other — %1")};
    for (int group : {1,2,3})
      if (counts[group]) filter->addItem(labels[group].arg(locale.toString(counts[group])),group);
  }
  if (selectedKind && counts[selectedKind]) filter->setCurrentIndex(filter->findData(selectedKind));
  const QSet<QString> keep(restoreFiles.begin(),restoreFiles.end());
  restoreFiles.clear();
  QTreeWidgetItem *current = nullptr, *firstSelected = nullptr, *firstVisible = nullptr;
  for (int n = 0; n < files->topLevelItemCount(); ++n) {
    auto* item = files->topLevelItem(n);
    if (item->isHidden()) continue;
    if (!firstVisible) firstVisible = item;
    const auto id = item->data(0,Qt::UserRole+1).toString();
    if (id == file) current = item;
    if (restore && keep.contains(id)) {
      item->setSelected(true);
      if (!firstSelected) firstSelected = item;
    }
  }
  if (!current) current = firstSelected;
  if (!current && filter->currentIndex() > 0) current = firstVisible;
  file = current ? current->data(0,Qt::UserRole+1).toString() : QString{};
  restoringFiles = false;
  resolvingCover = i && automaticCover.isEmpty() && get(data,"primary_preview").isEmpty() &&
                   (pictures->count() || legacy);
  syncPictures();
  emit filesReady();
  refreshDraft();
  emit detailsReady();
  auto primary = get(canEdit() ? window->drafts->overlay(data) : data, "primary_preview");
  if (fileIndexById(primary) < 0) primary = get(data, "primary_preview");
  if (!i) {
    files->hide();
    filter->hide();
    canvas->hide();
    emptyPreview->show();
    emptyFiles->show();
  } else if (!file.isEmpty()) {
    if (firstSelected || (restore && keep.empty() && !file.isEmpty()))
      files->setCurrentItem(current,0,QItemSelectionModel::NoUpdate);
    else files->setCurrentItem(current);
  } else if (const int chosen = fileIndexById(primary); chosen >= 0) {
    files->setCurrentItem(fileItem(chosen));
  } else if (resolvingCover) {
    showImage({});
  } else initialPreview();
  if (owner) prefetch();
}

void Inspector::initialPreview() {
  if (pictures->count()) {
    selectPreview(pictures->itemData(0).toInt());
    return;
  }
#ifdef AM_WITH_RENDER3D
  if (modelPanel->models->count()) {
    showReason(texts->count() ? tr("Choose 3D or Text to preview a file.") : tr("No image"),false);
    canvas->painted = [this] { emit frameReady(); };
    canvas->update();
    return;
  }
#endif
  for (int i = 0; i < viewers.size(); ++i)
    if (viewers.at(i).project && viewers.at(i).primary == Mode::picture) return selectPreview(i);
  if (!viewers.isEmpty()) selectPreview(texts->count() ? texts->itemData(0).toInt() : 0);
}

int Inspector::picturePosition(int fileIndex) const {
  int pos = 0;
  while (pos < pictures->count() && pictures->itemData(pos).toInt() != projectIndex &&
         pictures->itemData(pos).toInt() < fileIndex) ++pos;
  return pos;
}

void Inspector::syncPictures() {
  const int current = fileIndex(files->currentItem());
  pictures->setCurrentIndex(pictures->findData(current));
  const int count = pictures->count();
  pictures->setToolTip(plainTip(pictures->currentText()));
  pictures->setAccessibleDescription(pictures->currentIndex() < 0 ? QString() :
      tr("%1 of %2").arg(pictures->currentIndex()+1).arg(count));
  imageControls->setVisible(activeMode == Mode::picture && count > 0);
  syncModes();
  const bool previous = pictures->currentIndex() > 0;
  const bool next = pictures->currentIndex() >= 0 && pictures->currentIndex()+1 < count;
  if ((!previous && previousImage->hasFocus()) || (!next && nextImage->hasFocus()))
    pictures->setFocus();
  previousImage->setEnabled(previous);
  nextImage->setEnabled(next);
  syncCover();
}

void Inspector::stepPicture(int delta) {
  const int current = fileIndex(files->currentItem());
  // For a non-image, start at the insertion point in the ordered image list.
  const int selected = pictures->currentIndex();
  const int index = selected >= 0 ? selected + delta : picturePosition(current) - (delta < 0 ? 1 : 0);
  if (index < 0 || index >= pictures->count()) return;
  filter->setCurrentIndex(0);
  files->setCurrentItem(fileItem(pictures->itemData(index).toInt()));
}

void Inspector::syncModes() {
  const int current = fileIndexById(file);
  const bool imagesAvailable = pictures->count() > 0 ||
      (current >= 0 && activeMode == Mode::model && viewers.at(current).project);
  const bool textsAvailable = texts->count() > 0;
#ifdef AM_WITH_RENDER3D
  const bool modelsAvailable = modelPanel->models->count() > 0;
  modelPanel->showModel->setVisible(modelsAvailable && !imagesAvailable && !textsAvailable && file.isEmpty());
#else
  constexpr bool modelsAvailable = false;
#endif
  two->setVisible(imagesAvailable);
  three->setVisible(modelsAvailable);
  textMode->setVisible(textsAvailable);
  two->setChecked(activeMode == Mode::picture);
  three->setChecked(activeMode == Mode::model);
  textMode->setChecked(activeMode == Mode::text);
  const bool external = activeMode == Mode::none && !file.isEmpty();
  modes->setVisible(textsAvailable || (imagesAvailable && modelsAvailable) ||
                    (external && (imagesAvailable || modelsAvailable)));
}
void Inspector::selectPreview(int i) {
  filter->setCurrentIndex(0);
  auto* item = fileItem(i);
  if (files->currentItem() == item) showFile(i);
  else files->setCurrentItem(item);
}
#ifdef AM_WITH_RENDER3D
void Inspector::syncAxis(bool reset) {
  if (data.empty() || modelPanel->isHidden()) return;
  const auto& key = modelPanel->selection();
  const auto index = fileIndexById(key.file);
  if (index < 0 || key.asset != get(data.at("asset"),"id") || key.library != get(data,"library_id")) return;
  const auto& f = data.at("files")[index];
  if (key.sha != get(f,"sha256") || !f.contains("up_axis")) return;
  modelPanel->orientation(window->fileActions->orientation(key.identity(),get(f,"up_axis")),reset);
  const auto& warning = f.at("axis_warning").get_ref<const std::string&>();
  const auto notice = warning.empty() ? QString{} : guiMessage(warning);
  modelPanel->permissions(warning == am::model_axis::conflict ? notice : window->fileActions->reason(this),notice);
}
void Inspector::showModel(int index) {
  const auto& a = catalog->model->row(row);
  const auto& f = data.at("files")[index];
  model::Key key{a.library, a.id, file, get(f, "sha256")};
  if (modelPanel->view->hasFocus()) preview->setFocus();
  reasonPanel->hide();
  canvas->hide();
  imageControls->hide();
  previewHeader->hide();
  const auto request = modelPanel->select(index, key, window->options.safe);
  syncAxis();
  syncModes();
  syncCover();
  if (!request) return;
  const auto token = request->cancel.get_token();
  background(this, a.root.isEmpty() ? catalog->root : a.root, a.library, true, token,
    [key, token, request](Session& session) -> model::Scene {
      return std::make_shared<am::geometry::Mesh>(take(session.model_file(
          {key.library.toStdString(), key.asset.toStdString()}, key.file.toStdString(), token,
          [request](auto bytes, auto total) { request->progress(bytes, total); }, key.sha.toStdString())));
    },
    [this, request](model::Scene mesh, const QString& error) {
      modelPanel->receive(request, std::move(mesh), error);
    });
}
#endif

int Inspector::fileIndexById(const QString& id) const {
  if (id.isEmpty()) return -1;
  int index = 0;
  for (const auto& f : field(data, "files")) {
    if (get(f, "id") == id) return index;
    ++index;
  }
  return -1;
}

void Inspector::resolveCover() {
  if (!resolvingCover || coverPending) return;
  coverPending = true;
  const auto& a = catalog->model->row(row);
  const auto token = reads.get_token();
  background(this, a.root.isEmpty() ? catalog->root : a.root, a.library, true, token,
      [id = a.id.toStdString(), token](Session& s) { return take(s.gui_thumbnail(id, 512, token)); },
      [this](app::Thumbnail image, const QString& error) {
        coverPending = false;
        resolvingCover = !error.isEmpty();
        if (!resolvingCover && image.reason.empty()) registerCover(QString::fromStdString(image.file_id));
        syncCover();
      });
}

void Inspector::filesChanged(const QString& library, const QString& asset, const QString& changed) {
  neighbors.request_stop();
  nearby.clear();
  thumbs.clear();
  if (row < 0 || row >= catalog->model->rowCount()) return;
  const auto& a = catalog->model->row(row);
  if (a.library != library || a.id != asset) return;
  const QString keep = file;
#ifdef AM_WITH_RENDER3D
  if (modelPanel->view->scene() && !modelPanel->isHidden() && changed != keep) {
    modelPanel->remember();
  }
#else
  Q_UNUSED(changed);
#endif
  load(row, keep);
}

void Inspector::showFile(int i, bool picture) {
  if (i < 0 || i >= viewers.size()) return;
  resolveCover();
  images.request_stop();
  releasePicture();
  if (projectIndex >= 0) {
    pictures->removeItem(pictures->findData(projectIndex));
    projectIndex = -1;
  }
  projectCaption->hide();
  const auto& f = data.at("files")[i];
  if (file != get(f, "id")) {
    canvas->image = {};
    syncSensitive();
    canvas->painted = {};
    canvas->update();
  }
  file = get(f,"id");
  const bool usePicture = std::exchange(inheritPicture,false) || picture;
  activeMode = usePicture && viewers.at(i).modes.contains(Mode::picture) ? Mode::picture : viewers.at(i).primary;
  if (activeMode != Mode::text) textView->hide();
  textView->clear();
  textControls->setVisible(activeMode == Mode::text);
  reasonPanel->hide();
  note->clear();
#ifdef AM_WITH_RENDER3D
  if (activeMode == Mode::model) {
    showModel(i);
    return;
  }
  modelPanel->leave();
#endif
  if (activeMode == Mode::picture && viewers.at(i).project) {
    activeMode = Mode::none;
    syncPictures();
    showProject(i);
    return;
  }
  canvas->setVisible(activeMode == Mode::picture);
  syncPictures();
  if (activeMode == Mode::text) {
    showText(i);
  } else if (activeMode == Mode::picture) {
    lastImage = i;
    showImage(file);
  } else {
    showReason(tr("No built-in viewer for this file type."),true);
    emit frameReady();
  }
}

void Inspector::showProject(int index) {
#ifdef AM_PROJECT_PICTURES
  const auto& a = catalog->model->row(row);
  const auto& f = data.at("files")[index];
  const auto name = visibleName(get(f,"original_name"));
  const bool model = viewers[index].primary == Mode::model;
  canvas->hide();
  canvas->image = {};
  syncSensitive();
  canvas->painted = {};
  foregroundPicture = catalog->model;
  foregroundPicture->prioritizeView(this,true);
  images = std::stop_source{};
  const auto token = images.get_token();
  if (model && pictures->count()) {
    // Hypothesis: avoid a flash when falling back to an ordinary image.
    QTimer::singleShot(250,this,[this,token] {
      if (!token.stop_requested() && foregroundPicture) showReason(tr("Loading…"),false);
    });
  } else showReason(tr("Loading…"),false);
  const bool memory = window->options.safe || a.library != catalog->library || (owner ? owner : this)->storageReadOnly;
  background(this,a.root.isEmpty() ? catalog->root : a.root,a.library,memory,token,
    [ref = am::repository::AssetRef{a.library.toStdString(),a.id.toStdString()},
     selected = file.toStdString(), manifest = get(data,"manifest_sha256").toStdString(),
     cache = catalog->model->projectCache,token](Session& session) {
      return take(session.project_picture(ref,selected,manifest,512,*cache,token));
    },
    [this,index,name,model](app::Thumbnail result, QString error) {
      releasePicture();
      if (!error.isEmpty() || !result.reason.empty()) {
        if (error.isEmpty() && model && pictures->count()) {
          selectPreview(lastImage >= 0 ? lastImage : pictures->itemData(0).toInt());
          return;
        }
        activeMode = Mode::none;
        syncPictures();
        if (error.isEmpty()) {
          if (result.reason == "no_image") error = tr("No picture is saved in this project.");
          else if (result.reason == "too_large") error = tr("This project exceeds the picture preview limits.");
          else error = tr("This project's picture cannot be read.");
        }
        showReason(error,true);
        emit frameReady();
        return;
      }
      reasonPanel->hide();
      activeMode = Mode::picture;
      projectIndex = index;
      pictures->addItem(name,index);
      const auto label = tr("Picture saved in %1").arg(name);
      projectCaption->setToolTip(plainTip(label));
      projectCaption->setAccessibleName(label);
      projectCaption->setText(projectCaption->fontMetrics().elidedText(label,Qt::ElideMiddle,preview->contentsRect().width()-8));
      projectCaption->show();
      canvas->image = pixels(result);
      syncSensitive();
      canvas->painted = [this] { emit frameReady(); };
      canvas->show();
      canvas->update();
      syncPictures();
      emit imageReady(true);
    });
#else
  Q_UNUSED(index);
#endif
}

void Inspector::stepText(int delta) {
  const int index = texts->currentIndex() + delta;
  if (index >= 0 && index < texts->count()) selectPreview(texts->itemData(index).toInt());
}

void Inspector::showText(int i) {
  lastText = i;
  const int index = texts->findData(i);
  texts->setCurrentIndex(index);
  texts->setToolTip(plainTip(texts->currentText()));
  texts->setAccessibleDescription(tr("%1 of %2").arg(index+1).arg(texts->count()));
  if ((!index && previousText->hasFocus()) || (index+1 == texts->count() && nextText->hasFocus()))
    texts->setFocus();
  previousText->setEnabled(index > 0);
  nextText->setEnabled(index+1 < texts->count());
  textView->show();
  images = std::stop_source{};
  const auto token = images.get_token();
  const auto& a = catalog->model->row(row);
  background(this,a.root.isEmpty() ? catalog->root : a.root,a.library,true,token,
    [ref = am::repository::AssetRef{a.library.toStdString(),a.id.toStdString()},
     id = file.toStdString(), manifest = get(data,"manifest_sha256").toStdString(),token](Session& session) {
      return take(session.text_file(ref,id,manifest,token));
    },
    [this](app::TextPreview result, QString error) {
      if (!error.isEmpty() || !result.utf8 || result.utf8->empty()) {
        textView->hide();
        if (!error.isEmpty()) showReason(error,false);
        else if (!result.utf8) showReason(tr("Cannot read this file as text. Its encoding is unknown or it contains binary data."),true);
        else showReason(tr("This file is empty."),false);
      } else {
        static_cast<TextReader*>(textView)->display(QString::fromStdString(*result.utf8));
        if (result.partial) showReason(tr("Showing only the beginning of the file."),false);
      }
      emit frameReady();
    });
}

void Inspector::showImage(QString chosen) {
  images.request_stop();
  releasePicture();
  images = std::stop_source{};
  auto token = images.get_token();
  if (!chosen.isEmpty()) resolveCover();
  if (!chosen.isEmpty() && !owner) {
    canvas->image = {};
    syncSensitive();
    canvas->update();
  }
  note->clear();
  reasonPanel->hide();
  auto id = catalog->model->row(row).id.toStdString();
  background(
      this, catalog->model->row(row).root.isEmpty() ? catalog->root : catalog->model->row(row).root,
      catalog->model->row(row).library, window->options.safe || catalog->model->row(row).library != catalog->library, token,
      [id, chosen, token](Session& s) {
        return take(chosen.isEmpty() ? s.gui_thumbnail(id, 512, token) : s.file_thumbnail(id, chosen.toStdString(), token));
      },
      [this, id, token, chosen](app::Thumbnail result, QString error) {
        if (chosen.isEmpty() && error.isEmpty()) {
          resolvingCover = false;
          if (result.reason.empty()) registerCover(QString::fromStdString(result.file_id));
          syncCover();
          const int i = fileIndexById(QString::fromStdString(result.file_id));
          if (i < 0 || viewers.at(i).primary != Mode::picture) {
            initialPreview();
            return;
          }
        }
        if (!error.isEmpty()) {
          detailsError(error);
          return;
        }
        if (!result.reason.empty()) {
          showReason(result.reason == "no_image" || result.reason == "unsupported"
                         ? tr("Cannot decode the image") : why(result.reason),false);
          window->recordMessage(note->text(), am::log::Level::warning);
          canvas->painted = [this] { emit frameReady(); };
          canvas->update();
          return;
        }
        file = QString::fromStdString(result.file_id);
        for (int i = 0; i < files->topLevelItemCount(); ++i)
          if (get(data.at("files")[i], "id") == file) {
            QSignalBlocker block(files);
            auto* item = fileItem(i);
            if (files->currentItem() != item) files->setCurrentItem(item);
            activeMode = Mode::picture;
            lastImage = i;
            syncPictures();
            break;
          }
        // A prefetched frame or the current full image can already be visible.
        if (canvas->image.isNull()) {
          canvas->image = pixels(result);
          syncSensitive();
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
                showReason(problem.isEmpty() ? full.second : problem,false);
                window->recordMessage(note->text(), am::log::Level::warning);
                return;
              }
              canvas->image = std::move(full.first);
              syncSensitive();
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
#ifdef AM_WITH_RENDER3D
  modelPanel->view->useRenderer(source->modelPanel->view->backend());
#endif
  auto* layout = new QVBoxLayout(host);
  auto* bar = new QHBoxLayout;
  layout->addLayout(bar);
  QPushButton* back = nullptr;
  if (!host->isWindow()) {
    back = new QPushButton(tr("← Back to Catalog"));
    back->setObjectName("backToCatalog");
    bar->addWidget(back);
    connect(back,&QPushButton::clicked,host,&QWidget::close);
  }
  heading = plain();
  heading->setObjectName("viewerTitle");
  bar->addWidget(heading, 1);
  auto arrow = [&](const char* id, QString text, QString name, int step) {
    auto* key = new QToolButton;
    key->setObjectName(id);
    key->setText(text);
    key->setAccessibleName(name);
    key->setFocusPolicy(Qt::StrongFocus);
    bar->addWidget(key);
    connect(key,&QToolButton::clicked,this,[this,step] { navigate(step); });
    return key;
  };
  previousAsset = arrow("previousAsset",QStringLiteral("‹"),tr("Previous asset"),-1);
  assetPosition = new QLabel;
  assetPosition->setObjectName("assetPosition");
  bar->addWidget(assetPosition);
  nextAsset = arrow("nextAsset",QStringLiteral("›"),tr("Next asset"),1);
  if (back) {
    auto* button = new QPushButton(tr("Open in New Window"));
    bar->addWidget(button);
    connect(button, &QPushButton::clicked, this, [this] { owner->showViewer(true, row, file, this); });
    QWidget::setTabOrder({host,back,previousAsset,nextAsset,button,preview});
  } else {
    QWidget::setTabOrder({host,previousAsset,nextAsset,preview});
  }
  auto* split = new QSplitter;
  // Even a restored narrow splitter must leave both control strips usable.
  const auto metrics = preview->fontMetrics();
  preview->setMinimumSize(std::max(181,coverButton->sizeHint().width()+12),
                          std::max(240,metrics.height()*13));
  auto* filePanel = files->parentWidget();
  // The embedded viewer must fit even when the catalog shrinks below
  // the standalone window minimum. Let the table scroll in that case.
  filePanel->setMinimumWidth(host->isWindow()
      ? std::max(metrics.horizontalAdvance(tr("All — %1 files").arg(999)) + 110,
                 3*files->header()->minimumSectionSize()+32)
      : 181);
  split->addWidget(preview);
  split->addWidget(filePanel);
  split->setChildrenCollapsible(false);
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
  connect(catalog->model,&AssetListModel::countChanged,this,&Inspector::updateNavigation);
  auto stopped = [this] {
    if (!catalog->model->busy()) waiting = false;
    updateNavigation();
  };
  connect(catalog->model,&AssetListModel::failed,this,stopped);
  connect(catalog->model,&AssetListModel::stale,this,stopped);
  connect(catalog->model, &AssetListModel::inserted, this, [this](int) {
    const bool advance = std::exchange(waiting,false);
    updateNavigation();
    if (advance && row+1 < catalog->model->rowCount()) navigate(1);
    else prefetch();
  });
  connect(this, &Inspector::frameReady, owner, &Inspector::viewerPainted);
  qApp->installEventFilter(this);
}
void Inspector::open(bool external) {
  int i = catalog->selection->currentIndex().row();
  if (!catalog->selection->isRowSelected(i)) i = catalog->selection->selectedRows().value(0).row();
  showViewer(external, i, row == i ? file : QString());
}
void Inspector::showViewer(bool external, int index, const QString& selected, Inspector* source) {
  if (!source) source = this;
  if (index < 0 || index >= catalog->model->rowCount()) return;
  auto& host = external ? separate : viewer;
  if (host && host->isVisible()) {
    if (external) bringForward(host);
    else host->raise();
    return;
  }
  host = new QWidget(window, external ? Qt::Window : Qt::Widget);
  host->setObjectName(external ? "separateViewer" : "viewer");
#ifdef AM_WITH_RENDER3D
  if (!external) {
    catalog->model->prioritizeView(host, true);
    connect(host, &QObject::destroyed, catalog->model,
            [list = catalog->model](QObject* overlay) { list->prioritizeView(overlay, false); });
  }
#endif
  host->setWindowTitle(external ? tr("%1 — AM").arg(catalog->model->row(index).title) : tr("Asset Viewer"));
  host->setAccessibleName(host->windowTitle());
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
  if (external) {
    for (auto* id : {"asset.open_copy","asset.check_copy"}) host->addAction(window->actions.at(id));
    connect(qApp,&QApplication::focusChanged,browser,[browser] {
      if (!browser->window->closed) browser->window->refresh();
    },Qt::QueuedConnection);
  }
  connect(browser, &Inspector::editActionsChanged, window, &MainWindow::refresh);
  host->show();
  host->raise();
  host->setFocus();
  const bool transfer = index == source->row && !source->data.empty() && selected == source->file;
  if (transfer) {
    browser->nearby.insert(index, source->data);
    browser->thumbs.insert(index, source->canvas->image);
    browser->appearance(source->canvas->background.toStdString(), source->canvas->fit);
  }
  browser->load(index, selected, transfer ? source : nullptr);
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
  if (event->type() == QEvent::Resize && obj == projectCaption && !projectCaption->isHidden())
    projectCaption->setText(projectCaption->fontMetrics().elidedText(
        projectCaption->accessibleName(),Qt::ElideMiddle,projectCaption->width()));
  if (obj == files && event->type() == QEvent::KeyPress && files->hasFocus() &&
      !QApplication::activePopupWidget()) {
    const auto* key = static_cast<QKeyEvent*>(event);
    if (key->key() == Qt::Key_Delete && !key->modifiers()) {
      if (!singleFileHint().isEmpty()) return true;
      // Let explicit bindings win, even if their action is currently disabled.
      for (const auto& [id, binding] : resolveKeys(window->commands.all(), window->config.data.keys))
        if (id != "asset.trash" && binding.custom && binding.assigned == QKeySequence(Qt::Key_Delete))
          return true;
      auto* item = files->currentItem();
      if (!key->isAutoRepeat() && item && !item->isHidden() && window->fileActions->reason(this).isEmpty()) {
        const int i = fileIndex(item);
        if (i >= 0 && i < int(data.at("files").size()))
          window->fileActions->start("remove", this, get(data.at("files").at(i), "id"));
      }
      return true;
    }
  }
  if (obj->objectName() == "attentionNote" && event->type() == QEvent::KeyPress &&
      static_cast<QKeyEvent*>(event)->key() == Qt::Key_Escape) {
    auto* attentionInput = static_cast<QLineEdit*>(obj);
    attentionInput->setText(attentionInput->property("savedNote").toString());
    attentionInput->clearFocus();
    return true;
  }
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
    if (target == textView && key->key() != Qt::Key_Escape) return false;
#ifdef AM_WITH_RENDER3D
    if (target && target->hasFocus() && qobject_cast<ModelView*>(target) && ModelView::handles(*key)) return false;
    if (target && (target == preview || preview->isAncestorOf(target)) && !modelPanel->isHidden() &&
        key->modifiers() == Qt::NoModifier && (key->key() == Qt::Key_Left || key->key() == Qt::Key_Right)) {
      modelPanel->step(key->key() == Qt::Key_Right ? 1 : -1);
      return true;
    }
#endif
    if (target && (target == preview || preview->isAncestorOf(target)) &&
        key->modifiers() == Qt::NoModifier && (key->key() == Qt::Key_Left || key->key() == Qt::Key_Right)) {
      const int delta = key->key() == Qt::Key_Right ? 1 : -1;
      if (activeMode == Mode::text) stepText(delta);
      else if (activeMode == Mode::picture) stepPicture(delta);
      return true;
    }
  }
  if (!screen || !screen->isVisible()) return false;
  if (obj == window && event->type() == QEvent::Resize && !screen->isWindow()) screen->setGeometry(window->rect());
  if (obj == screen && event->type() == QEvent::Close) {
    if (!data.empty() && !window->closed && data.value("library_id", "") == catalog->library.toStdString()) {
      window->drafts->leave(get(data.at("asset"), "id"));
      QTimer::singleShot(0, catalog, [c = catalog] {
        if (!c->postponed.isEmpty()) {
          const auto pending = std::exchange(c->postponed, {});
          if (pending.last().toULongLong() == c->selectionVersion) c->revealCreated(pending.first());
        }
        c->model->checkIndex();
      });
    }
    cancel();
    owner->saveGeometry();
    QTimer::singleShot(0, window, &MainWindow::refresh);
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
    if (obj == files) return false;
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
void Inspector::setHeading(const QString& title) {
  if (!owner) {
    heading->setText(title);
    return;
  }
  const auto& asset = catalog->model->row(row);
  auto labels = states(asset);
  if (asset.edit != AssetRow::Clean) labels.append(asset.editText());
  if (screen->isWindow()) {
    screen->setWindowTitle(tr("%1 — AM").arg(title));
    screen->setAccessibleName(screen->windowTitle());
  } else {
    labels.prepend(title);
  }
  heading->setText(labels.join(" · "));
  heading->setToolTip(plainTip(heading->text()));
}

void Inspector::updateNavigation() {
  if (row < 0) return;
  auto* list = catalog->model;
  const bool all = subset.empty();
  const auto index = all ? row : subset.indexOf(row);
  const auto total = all ? list->total() : subset.size();
  const auto current = QLocale().toString(qlonglong(index+1));
  assetPosition->setText(total == -2 ? current : tr("%1 of %2").arg(current,
      total == -1 ? QStringLiteral("…") : QLocale().toString(qlonglong(total))));
  assetPosition->setToolTip(total == -2 ? tr("Count unavailable") : QString());
  const bool forward = all ? row+1 < list->rowCount() || list->more() || list->canRetryPage()
                           : index+1 < subset.size();
  auto enable = [this](QToolButton* key, bool on, QString reason) {
    if (!on && key->hasFocus()) screen->setFocus();
    key->setEnabled(on);
    key->setToolTip(on ? key->accessibleName() : reason);
    key->setAccessibleDescription(on ? QString() : reason);
  };
  enable(previousAsset,index > 0,tr("First asset"));
  enable(nextAsset,forward && !waiting,waiting ? tr("Loading more assets…") : tr("Last asset"));
}

void Inspector::navigate(int delta) {
  if (waiting && delta > 0) return;
  int i = subset.empty() ? row + delta : subset.value(subset.indexOf(row) + delta, -1);
  if (i == catalog->model->rowCount() && (catalog->model->more() || catalog->model->canRetryPage())) {
    waiting = true;
    updateNavigation();
    if (catalog->model->canRetryPage()) catalog->model->retryPage();
    else catalog->model->fetch();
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
          auto thumb = take(s.gui_thumbnail(id, 512, token));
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
