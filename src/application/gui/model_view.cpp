#include "model_view.hpp"
#include "catalog.hpp"

#include <QApplication>
#include <QKeyEvent>
#include <QMenu>
#include <QPainter>
#include <QPointer>
#include <cmath>

using namespace am::geometry;

ModelView::ModelView(QWidget* parent, model::Renderer* renderer) : QWidget(parent), renderer_(renderer) {
  setObjectName("modelCanvas");
  setAccessibleName(tr("3D model"));
  setFocusPolicy(Qt::StrongFocus);
  setMinimumSize(32, 32);
  setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);
  setContextMenuPolicy(Qt::PreventContextMenu);
}
ModelView::~ModelView() { detach(); }
void ModelView::detach() {
  stop_.request_stop();
  if (bound_) renderer_->bind(this, {});
  bound_ = dirty_ = false;
  if (uploading_) {
    uploading_ = false;
    emit uploadingChanged(false);
  }
  button_ = Qt::NoButton;
}
void ModelView::setScene(model::Scene mesh, Camera camera) {
  detach();
  mesh_ = std::move(mesh);
  camera_ = camera;
  image_ = {};
  emit frameCleared();
  update();
  schedule();
}
void ModelView::setUpAxis(UpAxis axis) {
  axis_ = axis;
  camera_ = preset(View::isometric);
  schedule();
}
void ModelView::background(QString value) {
  if (background_ == value) return;
  background_ = std::move(value);
  schedule();
}
QColor ModelView::color() const {
  if (background_ == "light") return Qt::white;
  if (background_ == "dark") return {32,32,32};
  if (background_ == "checkerboard") return {};
  return palette().color(QPalette::Base);
}
void ModelView::schedule() {
  if (!mesh_ || !isVisible() || size().isEmpty()) return;
  if (!bound_) {
    if (!renderer_) renderer_ = &model::renderer();
    uploading_ = true;
    emit uploadingChanged(true);
    renderer_->bind(this, mesh_);
    bound_ = true;
    stop_ = {};
  }
  // Only the UI thread writes the camera. Collapse input until completion.
  if (busy_) { dirty_ = true; return; }
  busy_ = true;
  dirty_ = false;
  const auto token = stop_.get_token();
  const auto ratio = devicePixelRatioF();
  const auto pixels = size() * ratio;
  const auto bg = color();
  renderer_->draw({mesh_, camera_, pixels, ratio, bg, token, axis_},
      [guard = QPointer<ModelView>(this), token, pixels, ratio, bg, axis = axis_](model::Frame frame) {
    if (!guard) return;
    guard->busy_ = false;
    if (!token.stop_requested() && guard->uploading_) {
      guard->uploading_ = false;
      emit guard->uploadingChanged(false);
    }
    if (!token.stop_requested() && guard->axis_ == axis && guard->isVisible() && ratio == guard->devicePixelRatioF() &&
        pixels == guard->size() * ratio && bg == guard->color()) {
      if (frame.error != model::Failure::none || frame.image.isNull()) {
        guard->detach();
        emit guard->failed(frame.error == model::Failure::unavailable ? tr("3D view needs OpenGL 3.3.")
                                                                     : tr("Could not draw the 3D model."));
        return;
      }
      guard->image_ = std::move(frame.image);
      guard->update();
      emit guard->rendered();
    }
    if (guard && guard->dirty_) guard->schedule();
  });
}
void ModelView::paintEvent(QPaintEvent*) {
  QPainter p(this);
  if (background_ == "checkerboard") {
    for (int y = 0; y < height(); y += 12)
      for (int x = 0; x < width(); x += 12)
        p.fillRect(x, y, 12, 12, ((x+y)/12)%2 ? Qt::gray : Qt::lightGray);
  } else p.fillRect(rect(), color());
  if (!image_.isNull()) {
    if (obscured) p.setRenderHint(QPainter::SmoothPixmapTransform);
    p.drawImage(rect(), pictureForPaint(image_, obscured, PicturePlace::model));
  }
}
void ModelView::resizeEvent(QResizeEvent*) { schedule(); }
void ModelView::showEvent(QShowEvent*) { schedule(); }
void ModelView::hideEvent(QHideEvent*) { detach(); }
void ModelView::fit() {
  camera_.pan = {};
  camera_.zoom = 1;
  schedule();
}
void ModelView::addViews(QMenu* menu) {
  menu->addAction(tr("Fit"), this, &ModelView::fit);
  auto add = [&](QString title, View view) {
    menu->addAction(title, this, [this, view] { camera_ = preset(view); schedule(); });
  };
  add(tr("Front"), View::front);
  add(tr("Side"), View::side);
  add(tr("Top"), View::top);
  add(tr("Isometric"), View::isometric);
}
bool ModelView::handles(const QKeyEvent& event) {
  const auto mods = event.modifiers() & ~Qt::KeypadModifier;
  if (mods != Qt::NoModifier && mods != Qt::ShiftModifier) return false;
  switch (event.key()) {
    case Qt::Key_Left: case Qt::Key_Right: case Qt::Key_Up: case Qt::Key_Down:
    case Qt::Key_Plus: return true;
    case Qt::Key_Minus: case Qt::Key_F: case Qt::Key_0: case Qt::Key_1:
    case Qt::Key_3: case Qt::Key_7: return mods == Qt::NoModifier;
    default: return false;
  }
}
bool ModelView::event(QEvent* e) {
  if (e->type() == QEvent::ShortcutOverride && hasFocus() && handles(*static_cast<QKeyEvent*>(e))) {
    e->accept();
    return true;
  }
  const bool result = QWidget::event(e);
  if (e->type() == QEvent::DevicePixelRatioChange || e->type() == QEvent::PaletteChange) schedule();
  return result;
}
void ModelView::keyPressEvent(QKeyEvent* e) {
  if (!hasFocus() || !handles(*e)) return QWidget::keyPressEvent(e);
  // Hypotheses for keyboard increments and pointer sensitivity.
  const auto k = e->key();
  switch (k) {
    case Qt::Key_F: return fit();
    case Qt::Key_1: camera_ = preset(View::front); break;
    case Qt::Key_3: camera_ = preset(View::side); break;
    case Qt::Key_7: camera_ = preset(View::top); break;
    case Qt::Key_0: camera_ = preset(View::isometric); break;
    case Qt::Key_Plus: case Qt::Key_Minus: magnify(camera_, k == Qt::Key_Plus ? 1.2 : 1/1.2); break;
    default: {
      const int x = (k == Qt::Key_Right) - (k == Qt::Key_Left);
      const int y = (k == Qt::Key_Down) - (k == Qt::Key_Up);
      if (e->modifiers().testFlag(Qt::ShiftModifier)) shift(camera_, x * .05, y * .05);
      else orbit(camera_, x * .15, -y * .15);
    }
  }
  schedule();
}
void ModelView::mousePressEvent(QMouseEvent* e) {
  setFocus(Qt::MouseFocusReason);
  button_ = e->button();
  start_ = last_ = e->position();
  moved_ = false;
}
void ModelView::mouseMoveEvent(QMouseEvent* e) {
  if (button_ == Qt::NoButton || !e->buttons().testFlag(button_)) return;
  if (!moved_ && (e->position() - start_).manhattanLength() < QApplication::startDragDistance()) return;
  moved_ = true;
  const auto d = (e->position() - last_) / std::min(width(), height());
  last_ = e->position();
  if (button_ == Qt::LeftButton) orbit(camera_, d.x() * 4, -d.y() * 4);
  else if (button_ == Qt::MiddleButton || button_ == Qt::RightButton) shift(camera_, d.x(), d.y());
  schedule();
}
void ModelView::mouseReleaseEvent(QMouseEvent* e) {
  const bool popup = e->button() == Qt::RightButton && button_ == Qt::RightButton && !moved_;
  button_ = Qt::NoButton;
  if (popup) emit menuRequested(e->pos());
}
void ModelView::mouseDoubleClickEvent(QMouseEvent* e) {
  if (e->button() == Qt::LeftButton) emit opened();
}
void ModelView::wheelEvent(QWheelEvent* e) {
  const auto at = (e->position() - QPointF(width() * .5, height() * .5)) / std::min(width(), height());
  magnify(camera_, std::pow(1.2, e->angleDelta().y() / 120.), at.x(), at.y());
  schedule();
}
