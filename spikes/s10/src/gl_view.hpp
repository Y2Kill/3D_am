#pragma once
#include <QOpenGLFunctions_3_3_Core>
#include <QOpenGLWidget>
#include <QString>

// Clears the buffer and draws one triangle with an OpenGL 3.3 core profile.
class GlView final : public QOpenGLWidget, protected QOpenGLFunctions_3_3_Core {
  Q_OBJECT
 public:
  using QOpenGLWidget::QOpenGLWidget;
  ~GlView() override;
  bool initialized() const { return ok_; }
  const QString& failure() const { return failure_; }
  int frames() const { return frames_; }

 protected:
  void initializeGL() override;
  void paintGL() override;

 private:
  bool ok_ = false;
  QString failure_ = QStringLiteral("initializeGL not called");
  int frames_ = 0;
  unsigned program_ = 0;
  unsigned vao_ = 0;
  unsigned vbo_ = 0;
};
