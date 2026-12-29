#pragma once
#include <QColor>
#include <QImage>
#include <functional>
#include <memory>
#include <stop_token>
#include <string_view>
#include "am/processing/geometry/camera.hpp"

namespace model {
using Scene = std::shared_ptr<const am::geometry::Mesh>;
struct Request {
  Scene mesh;
  am::geometry::Camera camera;
  QSize pixels;
  double ratio;
  QColor background;  // Invalid means checkerboard.
  std::stop_token stop;
  am::geometry::UpAxis axis = am::geometry::UpAxis::z;
  bool thumbnail = false;
};
am::geometry::UpAxis axisFromCode(std::string_view code);
// Safe to query before the first draw without starting the driver.
bool initializationFailed() noexcept;
enum class Failure { none, unavailable, draw };
struct Frame {
  QImage image;
  Failure error = Failure::none;
  QString renderer;
};
using Done = std::function<void(Frame)>;
// Called on the UI thread. Each visible view owns one binding.
class Renderer {
 public:
  virtual ~Renderer() = default;
  virtual void bind(const void* view, const Scene&) = 0;
  virtual void draw(Request request, Done done) = 0;
};
#ifdef AM_RENDER_TESTS
enum class Step { upload, draw, release };
// Installed once, before the drawing thread starts.
extern std::function<void(Step, std::stop_token, std::stop_token)> checkpoint;
#endif
Renderer& renderer();
int selftest();
}  // namespace model
