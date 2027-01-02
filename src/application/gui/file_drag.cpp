#include "file_drag.hpp"
#include "am/application/open_copy.hpp"
#include "application_launch.hpp"
#include "catalog.hpp"
#include "icons.hpp"
#include "inspector.hpp"
#include "translations.hpp"
#include "window.hpp"
#include "window_rules.hpp"
#include "working_copies.hpp"
#include <QApplication>
#include <QDrag>
#include <QDropEvent>
#include <QElapsedTimer>
#include <QHBoxLayout>
#include <QLabel>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QStatusBar>
#include <QUuid>
#include <QUrl>
#include <algorithm>

namespace cp = am::application::copies;
namespace {
constexpr auto mime = "application/x-am-working-files";
const QByteArray& marker() {
  static const auto id = QUuid::createUuid().toRfc4122();
  return id;
}
QString q(const std::string& s) { return QString::fromStdString(s); }
}

struct FileDrag::Batch {
  am::repository::AssetRef asset;
  std::filesystem::path root;
  std::vector<am::repository::FileVersion> targets;
  QStringList names, originals, ids;
  QList<bool> nested;
  std::vector<cp::Copy> prepared;
  QList<QUrl> urls;
  QElapsedTimer ready;
  QString error, progress;
  bool missing = false, conflict = false;
  std::stop_source cancel;
  quint64 epoch;
  void prepare(cp::Options options, std::optional<std::uintmax_t> available,
               const std::function<void(int)>& report) {
    auto token = cancel.get_token();
    cp::BatchCheck check;
    auto fail = [&](QString why) { error = tr("%1 — %2").arg(names.at(check.index),why); };
    auto problem = [&](const am::Error& e) {
      if (e.message_id == "am.app.unsafe_extract_path")
        fail(tr("This file or a reference in it is unsafe. Use Export instead."));
      else if (e.code == am::Errc::locked) fail(tr("The working copy is busy. Try again later."));
      else fail(guiMessage(e));
    };
    try {
      for (int i = 0; i < originals.size(); ++i)
        if (programs::blocked(originals[i])) {
          check.index = i;
          return fail(tr("This file type cannot be dragged safely."));
        }
      am::library::OpenOptions flags;
      flags.mode = am::library::Mode::read_only;
      auto lib = am::library::Library::open(root,flags);
      if (!lib) return problem(lib.error());
      auto checked = cp::check_batch(options,*lib,asset,targets,prepared,check,token,available);
      if (!checked) return problem(checked.error());
      if (!check.reuse) {
        prepared.clear();
        for (std::size_t i = 0; i < targets.size(); ++i) {
          if (token.stop_requested()) return;
          check.index = i;
          // Interrupt streaming up to publication. Once a member is published,
          // finish its dependencies to avoid leaving a half-issued folder.
          std::stop_source stream;
          auto interrupt = [&] { stream.request_stop(); };
          std::optional<std::stop_callback<decltype(interrupt)>> link(std::in_place,token,interrupt);
          options.point = [&](std::string_view point) {
            // A fresh nested path leaves directories behind if cancelled
            // after creation. Recovery only retries a completely empty tree.
            if (point == "before_publish" || (point == "preparing" && nested.at(i))) link.reset();
          };
          auto copy = cp::open(options,*lib,asset,targets[i],{},stream.get_token());
          if (!copy) return problem(copy.error());
          if (copy->issue) return problem(*copy->issue);
          prepared.push_back(std::move(*copy));
          report(int(i+1));
        }
      }
      for (std::size_t i = 0; i < prepared.size(); ++i) {
        if (token.stop_requested()) return;
        check.index = i;
        const auto& copy = prepared[i];
        const auto file = std::ranges::find(copy.files,"main",&cp::File::role);
        if (file == copy.files.end()) return fail(tr("The working file is missing."));
        const auto path = QString::fromStdU16String((copy.directory / q(file->relative).toStdU16String()).u16string());
        const auto outcome = programs::checkFile(originals.at(i),path,file->identity);
        if (outcome == programs::Launch::blocked || outcome == programs::Launch::warning)
          return fail(tr("This file cannot be dragged safely."));
        if (outcome != programs::Launch::started)
          return fail(tr("The working copy changed or cannot be read. Try again."));
        urls << QUrl::fromLocalFile(path);
        missing |= !copy.warnings.empty();
        conflict |= copy.conflict;
      }
    } catch (...) { fail(tr("Could not prepare the working copy.")); }
  }
};

bool FileDrag::own(const QMimeData* data) {
  return data && data->data(mime) == marker();
}

bool FileDrag::own(const QDropEvent* event) {
  return qobject_cast<FileDrag*>(event->source()) || own(event->mimeData());
}

FileDrag::FileDrag(Inspector* owner) : pane(owner), copies(owner->window->workingCopies) {
  hideStatus.setSingleShot(true);
  connect(owner,&QObject::destroyed,&hideStatus,[this] { cancelDrag(); });
  connect(&hideStatus,&QTimer::timeout,this,[this] { if (bar) bar->hide(); });
  // Filtering blocks the tree's signals while removing hidden rows.
  connect(selectionModel(),&QItemSelectionModel::selectionChanged,&hideStatus,[this] { if (batch) cancelDrag(); });
  connect(model(),&QAbstractItemModel::modelAboutToBeReset,&hideStatus,[this] { cancelDrag(); });
}
FileDrag::~FileDrag() {
  qApp->removeEventFilter(this);
  if (batch) batch->cancel.request_stop();
  delete tip;
  if (bar) bar->deleteLater();
}

void FileDrag::mousePressEvent(QMouseEvent* event) {
  if (event->button() == Qt::LeftButton) {
    origin = event->pos();
    pressed = indexAt(origin);
    deferred = !event->modifiers() && pressed.isValid() && selectionModel()->isSelected(pressed) &&
               selectedItems().size() > 1;
    if (deferred) {
      selectionModel()->setCurrentIndex(pressed,QItemSelectionModel::NoUpdate);
      return;
    }
  }
  QTreeWidget::mousePressEvent(event);
}

void FileDrag::mouseMoveEvent(QMouseEvent* event) {
  if (held) {
    if (!(event->buttons() & Qt::LeftButton)) releaseGesture();
    else showTip(event->globalPosition().toPoint());
    return;
  }
  if (pressed.isValid() && (event->buttons() & Qt::LeftButton)) {
    if ((event->pos()-origin).manhattanLength() >= QApplication::startDragDistance()) {
      deferred = false;
      const bool drag = selectionModel()->isSelected(pressed);
      caption = pressed.sibling(pressed.row(),0).data().toString();
      pressed = QPersistentModelIndex();
      if (drag) begin();
    }
    return;
  }
  QTreeWidget::mouseMoveEvent(event);
}

void FileDrag::mouseReleaseEvent(QMouseEvent* event) {
  if (event->button() == Qt::LeftButton) {
    if (held) { releaseGesture(); return; }
    if (deferred && pressed.isValid())
      selectionModel()->setCurrentIndex(pressed,QItemSelectionModel::ClearAndSelect|QItemSelectionModel::Rows);
    pressed = QPersistentModelIndex();
    deferred = false;
  }
  QTreeWidget::mouseReleaseEvent(event);
}

void FileDrag::releaseGesture() {
  held = false;
  if (tip) tip->hide();
}

void FileDrag::cancelDrag() {
  releaseGesture();
  if (batch) batch->cancel.request_stop();
  batch.reset();
  pending = false;
  qApp->removeEventFilter(this);
  if (bar) bar->hide();
}

bool FileDrag::eventFilter(QObject* obj,QEvent* event) {
  if (batch && (event->type() == QEvent::KeyPress || event->type() == QEvent::ShortcutOverride) &&
      static_cast<QKeyEvent*>(event)->key() == Qt::Key_Escape && window()->isActiveWindow()) {
    // A finished batch shows nothing to cancel. Drop it and let Esc do its usual job.
    if (!pending && !held) { cancelDrag(); return false; }
    event->accept();
    if (event->type() == QEvent::KeyPress) { cancelDrag(); setFocus(); }
    return true;
  }
  if (held && (((obj == viewport() || obj == this) && event->type() == QEvent::UngrabMouse) ||
      (obj == window() && event->type() == QEvent::WindowDeactivate) ||
      event->type() == QEvent::ApplicationDeactivate)) releaseGesture();
  if ((obj == this || obj == pane->screen) && (event->type() == QEvent::Hide || event->type() == QEvent::Close))
    cancelDrag();
  return false;
}

void FileDrag::display(QString message,bool preparing) {
  if (!bar) {
    bar = new QWidget;
    auto* layout = new QHBoxLayout(bar);
    layout->setContentsMargins(0,0,0,0);
    layout->setSpacing(rules::gap);
    status = new QLabel;
    status->setObjectName("dragStatus");
    status->setTextFormat(Qt::PlainText);
    status->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    stop = new QPushButton(tr("Cancel"));
    stop->setObjectName("cancelFileDrag");
    stop->setAutoDefault(false);
    connect(stop,&QPushButton::clicked,this,[this] { cancelDrag(); setFocus(); });
    layout->addWidget(status,1);
    layout->addWidget(stop);
    layout->addStretch();
    if (pane->screen) pane->screen->layout()->addWidget(bar);
    else pane->window->statusBar()->addPermanentWidget(bar,1);
  }
  hideStatus.stop();
  status->setMaximumWidth(status->fontMetrics().horizontalAdvance(message)+rules::gap);
  status->setText(message);
  status->setToolTip(message.toHtmlEscaped());
  if (stop->hasFocus() && !preparing) setFocus();
  stop->setVisible(preparing);
  bar->show();
  if (!preparing) hideStatus.start(rules::instructionMs);
}

void FileDrag::showTip(QPoint pos) {
  if (!tip) {
    tip = new QLabel(nullptr,Qt::ToolTip|Qt::WindowTransparentForInput|Qt::WindowDoesNotAcceptFocus);
    tip->setAttribute(Qt::WA_ShowWithoutActivating);
    tip->setAttribute(Qt::WA_TransparentForMouseEvents);
    tip->setTextFormat(Qt::PlainText);
    tip->setMargin(rules::gap);
    tip->setFrameShape(QFrame::Box);
  }
  tip->setPalette(palette());
  tip->setText(batch->progress);
  tip->adjustSize();
  tip->move(pos+QPoint(rules::margin,rules::margin));
  tip->show();
}

void FileDrag::begin() {
  auto* w = pane->window;
  if (!copies->available(pane,false)) return;
  if (copies->options.safe_mode) return display(tr("Dragging files is disabled in safe mode."),false);
  const auto& row = w->catalog->model->row(pane->row);
  const auto& payload = pane->data;
  if (row.id != q(payload.at("asset").at("id")) || row.library != q(payload.at("library_id"))) return;
  const auto ids = pane->selectedFiles();
  if (ids.empty()) return;
  const auto extra = ids.size()-1;
  if (extra) caption += extra == 1 ? tr(" + 1 file") : tr(" + %1 files").arg(extra);
  if (copies->dragging && copies->dragging != this) copies->dragging->cancelDrag();
  copies->dragging = this;
  if (pending && batch->ids == ids) {
    held = true;
    showTip(QCursor::pos());
    return;
  }
  auto request = std::make_shared<Batch>();
  request->asset = {row.library.toStdString(),row.id.toStdString()};
  request->root = (row.root.isEmpty() ? w->libraryPath : row.root).toStdU16String();
  request->epoch = w->generation;
  request->ids = ids;
  quint64 total = 0;
  QHash<QString,const nlohmann::json*> byId;
  for (const auto& entry : payload.at("files")) byId.insert(q(entry.at("id")),&entry);
  for (int i = 0; i < topLevelItemCount(); ++i) {
    auto* item = topLevelItem(i);
    if (item->isHidden() || !item->isSelected()) continue;
    const auto id = item->data(0,Qt::UserRole+1).toString();
    if (!byId.contains(id)) return;
    const auto& f = *byId.value(id);
    const auto size = q(f.at("size_bytes")).toULongLong();
    if (size > std::numeric_limits<quint64>::max()-total) return display(tr("The selection is too large."),false);
    total += size;
    request->targets.push_back({id.toStdString(),f.at("sha256").get<std::string>()});
    request->originals << q(f.at("original_name"));
    request->nested << q(f.at("original_path")).contains('/');
    request->names << item->text(0);
  }
  // Hypothesis: allow at most five minutes to complete an interrupted gesture.
  if (batch && !pending && batch->ids == ids && batch->ready.isValid() && batch->ready.elapsed() < 300000) {
    request->prepared = std::move(batch->prepared);
    request->ready = batch->ready;
  }
  cancelDrag();
  batch = request;
  pending = held = true;
  qApp->installEventFilter(this);
  const auto size = dataSizeText(double(total));
  request->progress = ids.size() == 1 ? tr("Preparing 1 file, %1…").arg(size)
                                      : tr("Preparing %1 files, %2…").arg(ids.size()).arg(size);
  display(request->progress,true);
  showTip(QCursor::pos());
  w->copyQueue.start([copies = copies,guard = QPointer<FileDrag>(this),request,
                      hook = beforePrepare,space = availableBytes,options = copies->options] {
    if (hook) hook(request->cancel.get_token());
    request->prepare(options,space,[&](int done) {
      QMetaObject::invokeMethod(copies,[guard,request,done] {
        if (!guard || guard->batch != request || done == request->names.size()) return;
        const auto msg = tr("%1 — %2 of %3 ready").arg(request->progress).arg(done).arg(request->names.size());
        guard->display(msg,true);
        if (guard->held) guard->tip->setText(msg);
      });
    });
    QMetaObject::invokeMethod(copies,[guard,request,copies = QPointer<WorkingCopies>(copies)] {
      if (guard && guard->batch == request && copies->current(request->epoch)) guard->finish(request);
      // The system drag runs a nested event loop, so the window may be gone by now.
      if (copies && !request->cancel.stop_requested()) copies->scan();
    });
  });
}

void FileDrag::finish(const std::shared_ptr<Batch>& request) {
  pending = false;
  const bool deliver = held && (QApplication::mouseButtons() & Qt::LeftButton);
  releaseGesture();
  if (!request->error.isEmpty()) {
    qApp->removeEventFilter(this);
    batch.reset();
    return display(request->error,false);
  }
  QString warning;
  if (request->missing) warning += tr(" Some references are missing or unsafe.");
  if (request->conflict) warning += tr(" The original has changed in the asset.");
  if (!deliver) {
    if (!request->ready.isValid()) request->ready.start();
    const auto remaining = std::max<qint64>(0,300000-request->ready.elapsed());
    QTimer::singleShot(int(remaining),this,[this,weak = std::weak_ptr<Batch>(request)] {
      if (batch && batch == weak.lock()) cancelDrag();
    });
    const auto ready = request->names.size() == 1 ? tr("%1 is ready. Drag it again.").arg(request->names.first())
        : tr("%1 files are ready. Drag them again.").arg(request->names.size());
    return display(ready+warning,false);
  }
  batch.reset();
  qApp->removeEventFilter(this);
  if (warning.isEmpty()) bar->hide();
  else display(warning.trimmed(),false);
  auto* drag = new QDrag(this);
  auto* payload = new QMimeData;
  payload->setUrls(request->urls);
  payload->setData(mime,marker());
  drag->setMimeData(payload);
  const auto name = fontMetrics().elidedText(caption,Qt::ElideMiddle,screen()->availableGeometry().width()/3);
  QSize logical(fontMetrics().horizontalAdvance(name)+icons::side+4*rules::gap,fontMetrics().height()+2*rules::gap);
  QPixmap image(logical*devicePixelRatioF());
  image.setDevicePixelRatio(devicePixelRatioF());
  image.fill(palette().base().color());
  {
    QPainter painter(&image);
    painter.setPen(palette().highlight().color());
    painter.drawRect(QRect(QPoint(),logical).adjusted(0,0,-1,-1));
    icons::get(icons::Name::FileType).paint(&painter,rules::gap,rules::gap,icons::side,icons::side);
    painter.setPen(palette().text().color());
    painter.drawText(QRect(icons::side+2*rules::gap,0,logical.width()-icons::side-3*rules::gap,logical.height()),
                     Qt::AlignLeft|Qt::AlignVCenter,name);
  }
  drag->setPixmap(image);
  drag->setHotSpot(QPoint(-rules::gap,-rules::gap));
  if (receiver) {
    receiver(*drag,Qt::CopyAction);
    drag->deleteLater();
  } else drag->exec(Qt::CopyAction,Qt::CopyAction);
}
