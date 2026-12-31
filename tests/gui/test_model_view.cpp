#include "model_panel.hpp"
#include <QSemaphore>
#include <QComboBox>
#include <atomic>
#include <array>
#include <cmath>
#include <memory>
#include <QApplication>
#include <QMenu>
#include <QSignalSpy>
#include <QTest>
#include <QTimer>
#include <QWindow>
#include <optional>
#include <utility>
#include <vector>

namespace {
model::Scene triangle() {
  auto mesh = std::make_shared<am::geometry::Mesh>();
  mesh->positions = {{-1,-1,0}, {1,-1,0}, {0,1,0}};
  mesh->indices = {0,1,2};
  mesh->bounds = {{-1,-1,0}, {1,1,0}};
  return mesh;
}
struct Manual : model::Renderer {
  int requests = 0;
  model::Request last{};
  model::Done finish;
  model::Scene bound;
  void bind(const void*, const model::Scene& scene) override { bound = scene; }
  void draw(model::Request request, model::Done done) override {
    QVERIFY(!finish);
    last = std::move(request);
    finish = std::move(done);
    ++requests;
  }
  void complete(model::Failure error = model::Failure::none) {
    QVERIFY(bool(finish));
    QImage image(last.pixels, QImage::Format_RGB32);
    image.fill(Qt::yellow);
    image.setDevicePixelRatio(last.ratio);
    auto done = std::exchange(finish, {});
    done({image, error, {}});
  }
};
}

class ModelTests : public QObject {
  Q_OBJECT
 private slots:
  void loading() {
    model::Loading state;
    auto first = state.begin();
    first->progress(2, 8);
    QCOMPARE(first->percent.load(), 25);
    auto next = state.begin();
    QVERIFY(first->cancel.stop_requested());
    QVERIFY(!state.current(first));
    first->progress(8, 8);
    QCOMPARE(next->percent.load(), -1);
    state.stop();
    QVERIFY(next->cancel.stop_requested());
    QVERIFY(!state.current(next));
    Manual worker;
    QWidget parent;
    ModelPanel panel(&parent);
    parent.show();
    panel.view->useRenderer(&worker);
    panel.models->addItem("first", 0);
    panel.models->addItem("last", 1);
    auto stale = panel.select(0, {"a","b","c","1"}, false);
    auto now = panel.select(1, {"a","b","d","2"}, false);
    panel.receive(stale, triangle(), {});
    QVERIFY(!panel.view->scene());
    panel.receive(now, triangle(), {});
    QVERIFY(panel.view->scene());
    panel.cancel();
    QVERIFY(!panel.view->scene());
    QVERIFY(worker.last.stop.stop_requested());
    worker.complete();
  }
  void controls() {
    Manual worker;
    ModelView view(nullptr, &worker);
    view.resize(300,200);
    view.show();
    view.activateWindow();
    view.setFocus();
    QTRY_VERIFY_WITH_TIMEOUT(view.hasFocus(), 30000);
    QCOMPARE(worker.requests, 0);
    view.setScene(triangle());
    QCOMPARE(worker.requests, 1);
    QCOMPARE(worker.last.pixels, view.size() * view.devicePixelRatioF());
    const auto original = view.camera().azimuth;
    for (int i=0; i<20; ++i) QTest::keyClick(&view, Qt::Key_Right);
    QCOMPARE(worker.requests, 1);
    QVERIFY(original != view.camera().azimuth);
    worker.complete();
    QCOMPARE(worker.requests, 2);
    QCOMPARE(worker.last.camera.azimuth, view.camera().azimuth);
    worker.complete();
    view.repaint();
    QCOMPARE(worker.requests, 2);
    QTest::keyClick(&view, Qt::Key_Left, Qt::ShiftModifier);
    QVERIFY(view.camera().pan[0] < 0);
    QTest::keyClick(&view, Qt::Key_Plus);
    QVERIFY(view.camera().zoom > 1);
    QTest::keyClick(&view, Qt::Key_Minus);
    QTest::keyClick(&view, Qt::Key_F);
    QCOMPARE(view.camera().pan[0], 0.);
    QCOMPARE(view.camera().zoom, 1.);
    QTest::keyClick(&view, Qt::Key_1);
    QCOMPARE(view.camera().azimuth, 0.);
    QTest::keyClick(&view, Qt::Key_3);
    QVERIFY(view.camera().azimuth > 1.5);
    QTest::keyClick(&view, Qt::Key_7);
    QVERIFY(view.camera().elevation > 1.5);
    QTest::keyClick(&view, Qt::Key_0);
    QCOMPARE(view.camera().azimuth, original);
    QSignalSpy menus(&view, &ModelView::menuRequested), open(&view, &ModelView::opened);
    for (auto b : {Qt::RightButton, Qt::MiddleButton, Qt::LeftButton}) {
      auto before = view.camera();
      QTest::mousePress(&view, b, {}, {40,40});
      QTest::mouseMove(&view, {90,60});
      QTest::mouseRelease(&view, b, {}, {90,60});
      if (b == Qt::LeftButton) QVERIFY(before.elevation != view.camera().elevation);
      else QVERIFY(before.pan != view.camera().pan);
    }
    QCOMPARE(menus.size(), 0);
    QTest::mouseClick(&view, Qt::RightButton);
    QCOMPARE(menus.size(), 1);
    QTest::mouseDClick(&view, Qt::LeftButton);
    QCOMPARE(open.size(), 1);
    QWheelEvent zoom({30,50}, {30,50}, {}, {0,120}, {}, {}, Qt::NoScrollPhase, false);
    QApplication::sendEvent(&view, &zoom);
    QVERIFY(view.camera().zoom > 1);
    QMenu menu;
    view.addViews(&menu);
    QCOMPARE(menu.actions().size(), 5);
    menu.actions().first()->trigger();
    QCOMPARE(view.camera().zoom, 1.);
  }

  void delivery() {
    Manual worker;
    auto view = std::make_unique<ModelView>(nullptr, &worker);
    QSignalSpy rendered(view.get(), &ModelView::rendered), failure(view.get(), &ModelView::failed);
    view->show();
    view->setScene(triangle());
    auto old = worker.last.stop;
    view->setScene(triangle());
    QVERIFY(old.stop_requested());
    worker.complete();
    QCOMPARE(rendered.size(), 0);
    view->resize(155,125);
    worker.complete();
    QCOMPARE(rendered.size(), 0);
    worker.complete();
    QCOMPARE(rendered.size(), 1);
    view->setUpAxis(am::geometry::UpAxis::y);
    view->setUpAxis(am::geometry::UpAxis::neg_x);
    worker.complete();
    QCOMPARE(rendered.size(), 1);
    QCOMPARE(worker.last.axis, am::geometry::UpAxis::neg_x);
    worker.complete();
    QCOMPARE(rendered.size(), 2);
    view->resize(181,140);
    QCOMPARE(view->grab().toImage().pixelColor(5,5), QColor(Qt::yellow));
    view->hide();
    QVERIFY(!worker.bound);
    worker.complete();
    QCOMPARE(rendered.size(), 2);
    view->show();
    worker.complete(model::Failure::unavailable);
    QCOMPARE(failure.first().first().toString(), "3D view needs OpenGL 3.3.");
    view->setScene(triangle());
    worker.complete(model::Failure::draw);
    QCOMPARE(failure.size(), 2);
    view->setScene(triangle());
    view.reset();
    QVERIFY(!worker.bound);
    QVERIFY(worker.last.stop.stop_requested());
    worker.complete();
  }
};

class Drawing : public QObject {
  Q_OBJECT
 public:
  bool unavailable = false;
 private slots:
  void draw() {
    struct Trace {
      std::atomic<int> uploads{0}, releases{0};
      std::atomic_bool holdUpload{false}, holdDraw{false}, paused{false};
    };
    auto trace = std::make_shared<Trace>();
    model::checkpoint = [trace](model::Step stage, std::stop_token stop, std::stop_token quit) {
      if (stage == model::Step::upload) ++trace->uploads;
      if (stage == model::Step::release) ++trace->releases;
      if ((stage == model::Step::upload && trace->holdUpload.exchange(false)) ||
          (stage == model::Step::draw && trace->holdDraw.exchange(false))) {
        QSemaphore gate;
        std::stop_callback cancel(stop, [&] { gate.release(); });
        std::stop_callback shutdown(quit, [&] { gate.release(); });
        trace->paused = true;
        if (!gate.tryAcquire(1, 30000)) qFatal("Drawing thread did not receive cancellation");
      }
    };
    auto& service = model::renderer();
    model::Request request{triangle(), am::geometry::preset(am::geometry::View::top), {256,192}, 2, QColor(32,32,32), {}};
    int second = 0;
    service.bind(this, request.mesh);
    service.bind(&second, request.mesh);
    std::optional<model::Frame> ready;
    auto done = [&](model::Frame result) { ready = std::move(result); };
    service.draw(request, done);
    QTRY_VERIFY_WITH_TIMEOUT(ready.has_value(), 30000);
    if (ready->error == model::Failure::unavailable) {
      unavailable = true;
      return;
    }
    QCOMPARE(ready->error, model::Failure::none);
    auto first = ready->image;
    QCOMPARE(first.size(), request.pixels);
    QCOMPARE(first.devicePixelRatio(), 2.);
    QCOMPARE(first.pixelColor(0,0), request.background);
    QVERIFY(first.pixelColor(128,96) != request.background);
    service.bind(this, {});
    ready.reset();
    service.draw(request, done);
    QTRY_VERIFY_WITH_TIMEOUT(ready.has_value(), 30000);
    QCOMPARE(ready->image, first);
    request.background = Qt::white;
    request.pixels = {200,130};
    ready.reset();
    service.draw(request, done);
    QTRY_VERIFY_WITH_TIMEOUT(ready.has_value(), 30000);
    QCOMPARE(ready->image.pixelColor(0,0), QColor(Qt::white));
    QCOMPARE(ready->image.size(), request.pixels);
    QCOMPARE(trace->uploads.load(), 1);
    QCOMPARE(trace->releases.load(), 0);
    service.bind(&second, {});
    QTRY_COMPARE_WITH_TIMEOUT(trace->releases.load(), 1, 30000);

    // Freeze a foreground upload to make the next two requests compete.
    trace->holdUpload = true;
    std::stop_source interrupted;
    auto blocking = request;
    blocking.stop = interrupted.get_token();
    service.bind(this, request.mesh);
    service.draw(blocking, [](model::Frame) {});
    QTRY_VERIFY_WITH_TIMEOUT(trace->paused.load(), 30000);
    std::vector<int> order;
    auto background = request;
    background.thumbnail = true;
    background.mesh = triangle();
    background.pixels = {256, 256};
    background.ratio = 1;
    service.draw(background, [&](model::Frame frame) {
      order.push_back(2);
      QCOMPARE(frame.image.pixelColor(0,0).alpha(), 0);
      const auto center = frame.image.pixelColor(128,128);
      QCOMPARE(center.alpha(), 255);
      QCOMPARE(center, first.pixelColor(128,96));
      QVERIFY(center.red() >= 70 && center.red() <= 205);
    });
    service.draw(request, [&](model::Frame frame) {
      order.push_back(1);
      QCOMPARE(frame.image, ready->image);
    });
    interrupted.request_stop();
    QTRY_COMPARE_WITH_TIMEOUT(order.size(), 2u, 30000);
    QCOMPARE(order.front(), 1);
    QCOMPARE(trace->releases.load(), 2);
    service.bind(this, {});
    trace->paused = false;

    // Compare lighting and silhouettes to an independently rotated asymmetric mesh.
    using namespace am::geometry;
    const auto original = request;
    auto source = std::make_shared<Mesh>();
    source->bounds = {{-2,-2,-2},{2,2,2}};
    source->positions = {{-2,-2,-2},{2,-1,-2},{0,2,-2},{-1,0,2}};
    source->indices = {0,2,1,0,1,3,1,2,3,2,0,3};
    request.camera = preset(View::isometric);
    const std::array axes{UpAxis::z,UpAxis::y,UpAxis::x,UpAxis::neg_z,UpAxis::neg_y,UpAxis::neg_x};
    for (std::size_t i = 0; i < axes.size(); ++i) {
      auto rotated = std::make_shared<Mesh>(*source);
      for (auto& v : rotated->positions) {
        const auto [x,y,z] = v;
        const std::array values{v,Position{x,-z,y},Position{-z,y,x},Position{-x,y,-z},
                                Position{-x,-z,-y},Position{z,y,-x}};
        v = values[i];
      }
      request.mesh = source;
      request.axis = axes[i];
      service.bind(this,request.mesh);
      ready.reset();
      service.draw(request,done);
      QTRY_VERIFY_WITH_TIMEOUT(ready.has_value(),30000);
      QVERIFY(!ready->image.isNull());
      const auto expected = ready->image;
      request.mesh = rotated;
      request.axis = UpAxis::z;
      service.bind(this,request.mesh);
      ready.reset();
      service.draw(request,done);
      QTRY_VERIFY_WITH_TIMEOUT(ready.has_value(),30000);
      QCOMPARE(ready->image,expected);
      service.bind(this,{});
    }
    request = original;

    // Sample interiors in the uncompressed FBO, away from MSAA boundaries.
    auto cube = std::make_shared<Mesh>();
    cube->positions = {{-1,-1,-1},{1,-1,-1},{1,1,-1},{-1,1,-1},
                       {-1,-1,1},{1,-1,1},{1,1,1},{-1,1,1}};
    cube->bounds = {{-1,-1,-1},{1,1,1}};
    cube->indices = {4,5,6,4,6,7,0,3,2,0,2,1,0,1,5,0,5,4,1,2,6,1,6,5,2,3,7,2,7,6,3,0,4,3,4,7};
    request.mesh = cube;
    request.pixels = {256,256};
    request.ratio = 1;
    service.bind(this, cube);
    for (auto axis : {UpAxis::z, UpAxis::y}) {
      for (int angle : {0,1,2}) {
        request.axis = axis;
        request.camera = preset(View::isometric);
        if (angle) orbit(request.camera, std::acos(-1.), 0.);
        if (angle == 2) request.camera.elevation *= -1;
        QImage viewImage;
        for (bool thumbnail : {false,true}) {
          request.thumbnail = thumbnail;
          ready.reset();
          service.draw(request,done);
          QTRY_VERIFY2_WITH_TIMEOUT(ready.has_value(), qPrintable(QString("angle %1, axis %2, thumbnail %3")
              .arg(angle).arg(int(axis)).arg(thumbnail)), 90000);
          QCOMPARE(ready->error, model::Failure::none);
          if (!thumbnail) viewImage = ready->image;
        }
        const int sign = angle == 2 ? -1 : 1;
        QList<QColor> colors;
        for (auto pt : {QPoint(128,128-54*sign),QPoint(81,128+27*sign),QPoint(175,128+27*sign)}) {
          const auto pixel = viewImage.pixelColor(pt);
          QCOMPARE(pixel,ready->image.pixelColor(pt));
          QCOMPARE(pixel.alpha(),255);
          colors.append(pixel);
        }
        for (const auto& palette : {QPalette(QColor(240,240,240)),QPalette(QColor(50,52,56))}) {
          for (auto channel : {&QColor::red,&QColor::green,&QColor::blue}) {
            for (int i=0; i<3; ++i) {
              const int value = (colors[i].*channel)();
              QVERIFY(value <= 255 * .85);
              QVERIFY(std::abs(value - (colors[(i+1)%3].*channel)()) >= 255 * .06);
              for (auto bg : {palette.base().color(),palette.alternateBase().color(),QColor(Qt::white),QColor(32,32,32)})
                QVERIFY2(std::abs(value - (bg.*channel)()) >= 255 * .06,
                         qPrintable(colors[i].name() + " on " + bg.name()));
            }
          }
        }
      }
    }
    service.bind(this,{});
    request = original;

    // Stop an upload at a known boundary, then exit during a draw.
    trace->holdUpload = true;
    std::stop_source cancel;
    request.stop = cancel.get_token();
    service.bind(this, request.mesh);
    ready.reset();
    service.draw(request, done);
    QTRY_VERIFY_WITH_TIMEOUT(trace->paused.load(), 30000);
    cancel.request_stop();
    service.bind(this, {});
    QTRY_VERIFY_WITH_TIMEOUT(ready.has_value(), 30000);
    QVERIFY(ready->image.isNull());
    trace->paused = false;
    trace->holdDraw = true;
    request.stop = {};
    service.bind(this, request.mesh);
    service.draw(request, [](model::Frame) { qFatal("Frame delivered after shutdown"); });
    QTRY_VERIFY_WITH_TIMEOUT(trace->paused.load(), 30000);
    // aboutToQuit must release the worker before destroying its surface.
  }
};

int main(int argc, char** argv) {
  QApplication app(argc, argv);
  app.setQuitOnLastWindowClosed(false);
  QTimer::singleShot(0, &app, [&] {
    if (app.arguments().contains("--draw")) {
      Drawing tests;
      const auto rc = QTest::qExec(&tests, 1, argv);
      if (tests.unavailable) qWarning("OpenGL 3.3 core unavailable");
      app.exit(tests.unavailable ? 77 : rc);
    } else {
      ModelTests tests;
      app.exit(QTest::qExec(&tests, argc, argv));
    }
  });
  return app.exec();
}
#include "test_model_view.moc"
