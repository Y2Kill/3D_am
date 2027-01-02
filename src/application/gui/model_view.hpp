#pragma once
#include <QWidget>
#include "model_renderer.hpp"

class QMenu;
class ModelView final : public QWidget {
  Q_OBJECT
 public:
  explicit ModelView(QWidget* parent, model::Renderer* renderer = nullptr);
  ~ModelView() override;
  void setScene(model::Scene mesh, am::geometry::Camera camera = am::geometry::preset(am::geometry::View::isometric));
  const model::Scene& scene() const { return mesh_; }
  am::geometry::Camera camera() const { return camera_; }
  am::geometry::UpAxis upAxis() const { return axis_; }
  void setUpAxis(am::geometry::UpAxis);
  void background(QString);
  void useRenderer(model::Renderer* value) { Q_ASSERT(!bound_); renderer_ = value; }
  model::Renderer* backend() const { return renderer_; }
  void fit();
  bool obscured = false;
  bool hasFrame() const { return !image_.isNull(); }

  void addViews(QMenu*);
  static bool handles(const QKeyEvent&);
 signals:
  void opened();
  void rendered();
  void frameCleared();
  void uploadingChanged(bool active);
  void failed(QString);
  void menuRequested(QPoint);
 protected:
  bool event(QEvent*) override;
  void keyPressEvent(QKeyEvent*) override;
  void mousePressEvent(QMouseEvent*) override;
  void mouseMoveEvent(QMouseEvent*) override;
  void mouseReleaseEvent(QMouseEvent*) override;
  void mouseDoubleClickEvent(QMouseEvent*) override;
  void wheelEvent(QWheelEvent*) override;
  void paintEvent(QPaintEvent*) override;
  void resizeEvent(QResizeEvent*) override;
  void showEvent(QShowEvent*) override;
  void hideEvent(QHideEvent*) override;
 private:
  void schedule();
  void detach();
  QColor color() const;
  model::Renderer* renderer_;
  model::Scene mesh_;
  bool uploading_ = false;
  am::geometry::Camera camera_;
  am::geometry::UpAxis axis_ = am::geometry::UpAxis::z;
  QString background_ = "theme";
  QImage image_;
  QPointF start_, last_;
  Qt::MouseButton button_ = Qt::NoButton;
  bool moved_ = false, busy_ = false, dirty_ = false, bound_ = false;
  std::stop_source stop_;
};
