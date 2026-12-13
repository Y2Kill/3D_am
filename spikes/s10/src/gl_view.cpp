#include "gl_view.hpp"

#include <QOpenGLContext>

namespace {
const char* kVs = "#version 330 core\nlayout(location=0) in vec2 p;\nvoid main(){gl_Position=vec4(p,0.0,1.0);}\n";
const char* kFs = "#version 330 core\nout vec4 c;\nvoid main(){c=vec4(0.9,0.5,0.1,1.0);}\n";
}  // namespace

GlView::~GlView() {
  if (!ok_) return;
  makeCurrent();
  glDeleteBuffers(1, &vbo_);
  glDeleteVertexArrays(1, &vao_);
  glDeleteProgram(program_);
  doneCurrent();
}

void GlView::initializeGL() {
  if (!context() || !context()->isValid()) {
    failure_ = QStringLiteral("no valid context");
    return;
  }
  if (!initializeOpenGLFunctions()) {
    const auto f = context()->format();
    failure_ = QStringLiteral("OpenGL 3.3 core unavailable (got %1.%2)").arg(f.majorVersion()).arg(f.minorVersion());
    return;
  }
  auto compile = [this](unsigned type, const char* src) {
    const unsigned s = glCreateShader(type);
    glShaderSource(s, 1, &src, nullptr);
    glCompileShader(s);
    int ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    return ok ? s : 0u;
  };
  const unsigned vs = compile(GL_VERTEX_SHADER, kVs);
  const unsigned fs = compile(GL_FRAGMENT_SHADER, kFs);
  if (!vs || !fs) {
    failure_ = QStringLiteral("shader compile failed");
    return;
  }
  program_ = glCreateProgram();
  glAttachShader(program_, vs);
  glAttachShader(program_, fs);
  glLinkProgram(program_);
  glDeleteShader(vs);
  glDeleteShader(fs);
  const float tri[] = {-0.6f, -0.5f, 0.6f, -0.5f, 0.0f, 0.6f};
  glGenVertexArrays(1, &vao_);
  glGenBuffers(1, &vbo_);
  glBindVertexArray(vao_);
  glBindBuffer(GL_ARRAY_BUFFER, vbo_);
  glBufferData(GL_ARRAY_BUFFER, sizeof(tri), tri, GL_STATIC_DRAW);
  glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, nullptr);
  glEnableVertexAttribArray(0);
  ok_ = true;
  failure_.clear();
}

void GlView::paintGL() {
  if (!ok_) return;
  glClearColor(0.1f, 0.1f, 0.15f, 1.0f);
  glClear(GL_COLOR_BUFFER_BIT);
  glUseProgram(program_);
  glBindVertexArray(vao_);
  glDrawArrays(GL_TRIANGLES, 0, 3);
  ++frames_;
}
