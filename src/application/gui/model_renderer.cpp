#include "model_renderer.hpp"

#include <QApplication>
#include <QOffscreenSurface>
#include <QOpenGLContext>
#include <QOpenGLFramebufferObject>
#include <QOpenGLFunctions_3_3_Core>
#include <QOpenGLShaderProgram>
#include <QOpenGLVersionFunctionsFactory>
#include <QTimer>
#include <algorithm>
#include <atomic>
#include <iterator>
#include <utility>
#include <condition_variable>
#include <deque>
#include <iostream>
#include <map>
#include <mutex>
#include <thread>
#include <span>
#include <limits>

namespace model {
#ifdef AM_RENDER_TESTS
std::function<void(Step, std::stop_token, std::stop_token)> checkpoint;
#endif
namespace {
using namespace am::geometry;
std::atomic_bool failedToOpen{false};
constexpr auto vertex = R"(#version 330 core
layout(location=0) in vec3 position;
uniform vec3 rightAxis, upAxis, toward;
uniform float diameter;
uniform vec2 scale, offset;
out vec3 eye;
void main() {
  vec3 p = position / diameter;
  eye = vec3(dot(rightAxis,p), dot(upAxis,p), dot(toward,p));
  vec2 screen = eye.xy * scale + offset;
  // Read back directly in QImage scanline order.
  gl_Position = vec4(screen.x, -screen.y, -eye.z, 1.0);
})";
constexpr auto fragment = R"(#version 330 core
in vec3 eye;
out vec4 color;
uniform vec3 direction[4], intensity[4];
uniform int lights;
uniform bool thumbnail;
void main() {
  vec3 n = normalize(cross(dFdy(eye), dFdx(eye)));
  vec3 c = vec3(0.20, 0.23, 0.27);
  for (int i=0; i<lights; ++i)
    c += intensity[i] * max(0.0, dot(n,normalize(direction[i])));
  if (thumbnail) {
    // Keep flat faces distinct from both the light and dark card backgrounds.
    float gray = 0.29 + 0.40 * max(0.0, dot(n,normalize(direction[0])))
                      + 0.16 * max(0.0, dot(n,normalize(direction[1])))
                      + 0.23 * max(0.0, dot(n,normalize(direction[2])));
    c = vec3(gray);
  }
  color = vec4(c,1.0);
})";
// Hypothesis: key, fill and rim lights in camera coordinates.
constexpr DirectionalLight rig[] = {
    {{-0.45f, 0.75f, 0.65f}, {0.63f, 0.63f, 0.62f}},
    {{0.8f, 0.05f, 0.5f}, {0.23f, 0.27f, 0.32f}},
    {{0.15f, 0.8f,-0.65f}, {0.42f, 0.47f, 0.53f}}};
QVector3D vectorOf(Position p) { return {p[0], p[1], p[2]}; }
struct Buffers {
  std::weak_ptr<const Mesh> mesh;
  GLuint vao = 0, vertices = 0, indices = 0;
};
using Bindings = std::map<const void*, const Mesh*>;

// Constructed and destroyed entirely on the drawing thread.
class Device {
  QOpenGLContext context;
  QOpenGLFunctions_3_3_Core* f = nullptr;
  QOpenGLShaderProgram program;
  std::map<const Mesh*, Buffers> buffers;
  struct Targets {
    std::unique_ptr<QOpenGLFramebufferObject> target, resolved;
  } viewTargets, thumbnailTargets;
  GLint samples = 0;
 public:
  QString name;
  Failure open(QOffscreenSurface& surface) {
    context.setFormat(surface.requestedFormat());
    if (!surface.isValid() || !context.create() || context.isOpenGLES() || !context.makeCurrent(&surface) ||
        context.format().version() < qMakePair(3, 3) || context.format().profile() != QSurfaceFormat::CoreProfile)
      return Failure::unavailable;
    f = QOpenGLVersionFunctionsFactory::get<QOpenGLFunctions_3_3_Core>(&context);
    if (!f || !f->initializeOpenGLFunctions()) return Failure::unavailable;
    name = QString::fromLatin1(reinterpret_cast<const char*>(f->glGetString(GL_RENDERER)));
    f->glGetIntegerv(GL_MAX_SAMPLES, &samples);
    samples = std::clamp(samples, 0, 4);  // Hypothesis for edge quality.
    if (!program.addShaderFromSourceCode(QOpenGLShader::Vertex, vertex) ||
        !program.addShaderFromSourceCode(QOpenGLShader::Fragment, fragment) || !program.link() || !program.bind())
      return Failure::draw;
    static_assert(std::size(rig) <= 4);
    program.setUniformValue("lights", int(std::size(rig)));
    for (int i = 0; i < int(std::size(rig)); ++i) {
      const auto suffix = "[" + QByteArray::number(i) + "]";
      program.setUniformValue(("direction" + suffix).constData(), vectorOf(rig[i].direction));
      program.setUniformValue(("intensity" + suffix).constData(), vectorOf(rig[i].color));
    }
    return Failure::none;
  }

  void release(const Bindings& live) {
    if (!f || !context.isValid()) return;
    for (auto it = buffers.begin(); it != buffers.end();) {
      if (!it->second.mesh.expired() && std::any_of(live.begin(), live.end(),
          [&](const auto& pair) { return pair.second == it->first; })) ++it;
      else {
        destroy(it->second);
        it = buffers.erase(it);
      }
    }
    if (live.empty()) viewTargets = {};
  }
  ~Device() { release({}); }

  QImage render(const Request& r, std::stop_token quit) {
    auto cancelled = [&] { return quit.stop_requested() || r.stop.stop_requested(); };
    if (cancelled() || !context.isValid() || !program.bind()) return {};
    auto& b = buffers[r.mesh.get()];
    if (b.mesh.expired()) {
      destroy(b);
#ifdef AM_RENDER_TESTS
      if (checkpoint) checkpoint(Step::upload, r.stop, quit);
      if (cancelled()) return {};
#endif
      f->glGenVertexArrays(1, &b.vao);
      f->glBindVertexArray(b.vao);
      auto upload = [&](GLuint& id, GLenum kind, const auto& data) {
        const auto bytes = std::as_bytes(std::span(data));
        f->glGenBuffers(1, &id);
        f->glBindBuffer(kind, id);
        f->glBufferData(kind, GLsizeiptr(bytes.size()), nullptr, GL_STATIC_DRAW);
        if (f->glGetError()) return false;
        constexpr std::size_t chunk = 2 << 20;  // Hypothesis: cancellation granularity.
        for (std::size_t at = 0; at < bytes.size(); at += chunk) {
          if (cancelled()) return false;
          f->glBufferSubData(kind, GLintptr(at), GLsizeiptr(std::min(chunk, bytes.size() - at)), bytes.data() + at);
          if (f->glGetError()) return false;
        }
        return true;
      };
      if (!upload(b.vertices, GL_ARRAY_BUFFER, r.mesh->positions) ||
          !upload(b.indices, GL_ELEMENT_ARRAY_BUFFER, r.mesh->indices)) {
        destroy(b);
        return {};
      }
      f->glEnableVertexAttribArray(0);
      f->glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 0, nullptr);
      b.mesh = r.mesh;
    }
    auto& targets = r.thumbnail ? thumbnailTargets : viewTargets;
    auto& [target, resolved] = targets;
    if (cancelled() || !allocate(targets, r.pixels) || !target->bind()) return {};
    program.setUniformValue("thumbnail", int(r.thumbnail));
    const auto p = project(r.camera, r.mesh->bounds, r.pixels.width(), r.pixels.height(), r.axis);
    program.setUniformValue("rightAxis", vectorOf(p.right));
    program.setUniformValue("upAxis", vectorOf(p.up));
    program.setUniformValue("toward", vectorOf(p.toward));
    program.setUniformValue("diameter", float(std::clamp(p.diameter, double(std::numeric_limits<float>::min()),
                                                         double(std::numeric_limits<float>::max()))));
    program.setUniformValue("scale", QVector2D(float(p.scale[0]), float(p.scale[1])));
    program.setUniformValue("offset", QVector2D(float(p.offset[0]), float(p.offset[1])));
    f->glBindVertexArray(b.vao);
    f->glViewport(0, 0, r.pixels.width(), r.pixels.height());
    f->glEnable(GL_DEPTH_TEST);
    const auto c = !r.thumbnail && r.background.isValid() ? r.background : QColor(Qt::transparent);
    f->glClearColor(c.redF(), c.greenF(), c.blueF(), c.alphaF());
    f->glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    f->glDrawElements(GL_TRIANGLES, GLsizei(r.mesh->indices.size()), GL_UNSIGNED_INT, nullptr);
#ifdef AM_RENDER_TESTS
    if (checkpoint) checkpoint(Step::draw, r.stop, quit);
#endif
    if (cancelled()) return {};
    if (resolved) {
      QOpenGLFramebufferObject::blitFramebuffer(resolved.get(), target.get());
      if (!resolved->bind()) return {};
    }
    QImage image(r.pixels, QImage::Format_RGBA8888_Premultiplied);
    if (image.isNull() || cancelled()) return {};
    f->glReadPixels(0, 0, r.pixels.width(), r.pixels.height(), GL_RGBA, GL_UNSIGNED_BYTE, image.bits());
    if (f->glGetError() || !context.isValid()) return {};
    image.setDevicePixelRatio(r.ratio);
    return image;
  }

 private:
  void destroy(Buffers& b) {
#ifdef AM_RENDER_TESTS
    if (b.vao && checkpoint) checkpoint(Step::release, {}, {});
#endif
    if (b.vao) f->glDeleteVertexArrays(1, &b.vao);
    if (b.vertices) f->glDeleteBuffers(1, &b.vertices);
    if (b.indices) f->glDeleteBuffers(1, &b.indices);
    b = {};
  }
  bool allocate(Targets& targets, QSize size) {
    auto& [target, resolved] = targets;
    if (target && target->size() == size && target->isValid()) return true;
    resolved.reset();
    target.reset();
    QOpenGLFramebufferObjectFormat format;
    format.setAttachment(QOpenGLFramebufferObject::Depth);
    format.setSamples(samples);
    target = std::make_unique<QOpenGLFramebufferObject>(size, format);
    if (samples && !target->isValid()) {
      samples = 0;
      return allocate(targets, size);
    }
    if (!target->isValid()) return false;
    if (target->format().samples() > 0) {
      resolved = std::make_unique<QOpenGLFramebufferObject>(size);
      if (!resolved->isValid()) { target.reset(); return false; }
    }
    return true;
  }
};

struct Job { Request request; Done done; };
class Service final : public QObject, public Renderer {
  QOffscreenSurface surface;
  std::mutex mutex;
  std::condition_variable wake;
  std::deque<Job> pending, thumbnails;
  Bindings bindings;
  bool changed = false;
  std::jthread thread;
 public:
  explicit Service(QObject* parent) : QObject(parent) {
    QSurfaceFormat format;
    format.setVersion(3, 3);
    format.setProfile(QSurfaceFormat::CoreProfile);
    surface.setFormat(format);
    surface.create();
    connect(qApp, &QCoreApplication::aboutToQuit, this, &Service::finish);
    thread = std::jthread([this](std::stop_token quit) { run(quit); });
  }
  ~Service() override { finish(); }
  void bind(const void* view, const Scene& mesh) override {
    std::lock_guard lock(mutex);
    if (mesh) bindings[view] = mesh.get();
    else bindings.erase(view);
    changed = true;
    wake.notify_one();
  }
  void draw(Request request, Done done) override {
    std::lock_guard lock(mutex);
    auto& queue = request.thumbnail ? thumbnails : pending;
    queue.push_back({std::move(request), std::move(done)});
    wake.notify_one();
  }
 private:
  void finish() {
    if (!thread.joinable()) return;
    {
      std::lock_guard lock(mutex);
      thread.request_stop();
    }
    wake.notify_one();
    thread.join();
    surface.destroy();
  }
  void run(std::stop_token quit) {
    std::unique_ptr<Device> device;
    Failure failure = Failure::draw;
    try {
      device = std::make_unique<Device>();
      failure = device->open(surface);
    } catch (...) { device.reset(); }
    failedToOpen.store(failure != Failure::none);
    for (;;) {
      Bindings live;
      Job job;
      {
        std::unique_lock lock(mutex);
        wake.wait(lock, [&] { return quit.stop_requested() || changed || !pending.empty() || !thumbnails.empty(); });
        if (quit.stop_requested()) return;
        if (changed) { live = bindings; changed = false; }
        else {
          auto& queue = pending.empty() ? thumbnails : pending;
          job = std::move(queue.front());
          queue.pop_front();
          if (job.request.thumbnail) live = bindings;
        }
      }
      if (!job.done) {
        if (failure == Failure::none) device->release(live);
        continue;
      }
      Frame result;
      result.error = failure;
      if (failure == Failure::none && !job.request.stop.stop_requested()) {
        result.renderer = device->name;
        try { result.image = device->render(job.request, quit); } catch (...) { result.image = {}; }
        // A thumbnail has no persistent view binding, even after cancellation.
        if (job.request.thumbnail) device->release(live);
        if (result.image.isNull()) result.error = Failure::draw;
      }
      if (!quit.stop_requested())
        QMetaObject::invokeMethod(this, [done = std::move(job.done), result = std::move(result)]() mutable {
          done(std::move(result));
        }, Qt::QueuedConnection);
    }
  }
};
}  // namespace

bool initializationFailed() noexcept { return failedToOpen.load(); }

am::geometry::UpAxis axisFromCode(std::string_view code) {
  using Axis = am::geometry::UpAxis;
  if (code == "x") return Axis::x;
  if (code == "y") return Axis::y;
  if (code == "neg_x") return Axis::neg_x;
  if (code == "neg_y") return Axis::neg_y;
  if (code == "neg_z") return Axis::neg_z;
  return Axis::z;
}

Renderer& renderer() {
  static auto* service = new Service(qApp);
  return *service;
}

int selftest() {
  auto mesh = std::make_shared<Mesh>();
  mesh->positions = {{-1,-1,0}, {1,-1,0}, {0,1,0}};
  mesh->indices = {0,1,2};
  mesh->bounds = {{-1,-1,0}, {1,1,0}};
  Request request{mesh, preset(View::top), {128,96}, 1, QColor(26, 38, 50), {}};
  auto& service = renderer();
  service.bind(&request, mesh);
  service.draw(request, [&](Frame frame) {
    if (frame.error == Failure::unavailable) {
      std::cerr << "OpenGL 3.3 core unavailable\n";
      qApp->exit(77);
      return;
    }
    const auto& image = frame.image;
    const bool ok = image.size() == request.pixels && !frame.renderer.isEmpty() &&
        image.pixelColor(1,1) == request.background && image.pixelColor(64,48) != request.background;
    std::cout << "selftest_3d=" << (ok ? "ok" : "failed") << " renderer=" << frame.renderer.toStdString() << '\n';
    qApp->exit(ok ? 0 : 1);
  });
  return qApp->exec();
}
}  // namespace model
