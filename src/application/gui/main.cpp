#include "am/foundation/version.hpp"
#ifdef AM_GUI_CONTAINER
#include "am/application/development.hpp"
#include "translations.hpp"
#include <QFontDatabase>
#include <QFontMetrics>
#include <thread>
#endif
#include "window.hpp"
#ifdef AM_WITH_RENDER3D
#include "model_renderer.hpp"
#endif
#include <QApplication>
#include "icons.hpp"
#include <QElapsedTimer>
#include <QMenuBar>
#include <QToolButton>
#include <QTimer>
#include <QTranslator>
#include <iostream>
#include <string_view>

#ifdef Q_OS_WIN
#include <windows.h>
#include <cstdio>

namespace {
void connectOutput() {
  // The CRT already owns redirected streams. Attaching must not reopen them.
  const auto redirected = [](DWORD stream) {
    const auto type = GetFileType(GetStdHandle(stream));
    return type == FILE_TYPE_DISK || type == FILE_TYPE_PIPE;
  };
  const bool out = redirected(STD_OUTPUT_HANDLE);
  const bool err = redirected(STD_ERROR_HANDLE);
  if ((out && err) || !AttachConsole(ATTACH_PARENT_PROCESS)) return;
  FILE* console = nullptr;
  if (!out) freopen_s(&console, "CONOUT$", "w", stdout);
  if (!err) freopen_s(&console, "CONOUT$", "w", stderr);
}
}  // namespace
#endif

#ifdef AM_GUI_MEASURE
#include "measure.hpp"
#endif

int main(int argc, char** argv) {
#ifdef Q_OS_WIN
  connectOutput();
#endif
  if (argc == 2 && std::string_view(argv[1]) == "--version") {
#ifdef AM_GUI_CONTAINER
    auto result = am::application::development_command("version", {});
    if (!result) return 4;
    std::cout << result->text;
#else
    std::cout << am::kAppName << ' ' << am::kAppVersion
              << " (asset format v" << am::kAssetFormatVersion << ")\n";
#endif
    return 0;
  }
  QElapsedTimer clock;
  clock.start();
#ifdef AM_GUI_MEASURE
  MeasureApplication app(argc, argv);
  const auto qtReady = clock.nsecsElapsed();
#else
  QApplication app(argc, argv);
  app.setWindowIcon(icons::application());
#endif
#ifdef AM_GUI_CONTAINER
#ifdef AM_WITH_RENDER3D
  if (app.arguments().contains("--selftest-3d")) {
    if (app.arguments().contains("--safe-mode")) return 2;
    return model::selftest();
  }
#endif
  // Take the application font on the GUI thread. Each worker uses its own
  // font and metrics, and the jthread joins before QApplication is destroyed.
  std::jthread fontWorker;
  try {
    fontWorker = std::jthread([font = QApplication::font()
#ifdef AM_GUI_MEASURE
                               , timer = clock, &trace = app.fontTrace
#endif
    ]() mutable {
      try {
#ifdef AM_GUI_MEASURE
        trace.startNs = timer.nsecsElapsed();
#endif
        (void)QFontDatabase::families();
#ifdef AM_GUI_MEASURE
        trace.familiesNs = timer.nsecsElapsed();
#endif
        const auto sample = QStringLiteral("Model Деталь 模型");
        (void)QFontMetrics(font).horizontalAdvance(sample);
        font.setWeight(QFont::DemiBold);
        (void)QFontMetrics(font).horizontalAdvance(sample);
#ifdef AM_GUI_MEASURE
        trace.endNs.store(timer.nsecsElapsed(), std::memory_order_release);
#endif
      } catch (...) {
        // Font initialization can fall back to the normal on-demand path.
      }
    });
  } catch (...) {
    // A failed worker launch must not prevent startup.
  }
#endif
#ifndef AM_GUI_CONTAINER
  QTranslator english;
  const bool translated = english.load(QStringLiteral(":/i18n/am_gui_en.qm"))
                          && app.installTranslator(&english);
#endif
#ifdef AM_GUI_CONTAINER
  const auto args = app.arguments();
  const auto index = args.indexOf("--config-dir");
  WindowOptions options;
  options.safe = args.contains("--safe-mode");
  options.noLog = args.contains("--no-log");
  options.logDir = qEnvironmentVariable("AM_LOG_DIR");
  options.logLevel = qEnvironmentVariable("AM_LOG_LEVEL");
  for (const auto& key : {QString("--log-dir"), QString("--log-level")}) {
    for (qsizetype i = 1; i < args.size(); ++i) {
      if (args[i] != key && !args[i].startsWith(key + "=")) continue;
      auto value = args[i] == key ? args.value(i + 1) : args[i].mid(key.size() + 1);
      if (value.isEmpty() || value.startsWith("--")) {
        std::cerr << "Missing logging option value\n";
        return 2;
      }
      (key == "--log-dir" ? options.logDir : options.logLevel) = value;
    }
  }
  options.executableDir = app.applicationDirPath();
  if (index >= 0) {
    options.configDir = args.value(index + 1);
    if (options.configDir.isEmpty() || options.configDir.startsWith("--")) {
      std::cerr << "Missing configuration directory\n";
      return 2;
    }
  }
#ifdef AM_GUI_TESTING
  if (args.contains("--selftest") && qEnvironmentVariableIsSet("AM_GUI_TEST_EXE_DIR"))
    options.executableDir = qEnvironmentVariable("AM_GUI_TEST_EXE_DIR");
#endif
#ifdef AM_GUI_MEASURE
  const QStringList scenarios{"viewer", "catalog", "search", "cards", "32", "64", "96"};
  if (args.size() != 6 || args[1] != "--measure" || !scenarios.contains(args[2]) || index != 3) {
    std::cerr << "Usage: am_measure_catalog_window --measure viewer|catalog|search|cards|32|64|96 --config-dir DIR LIBRARY\n";
    return 2;
  }
  options.initialLibrary = args.last();
  options.mark = [&app, timer = clock](const char* name) {
    const auto at = static_cast<double>(timer.nsecsElapsed()) / 1e6;
    QMutexLocker lock(&app.marksMutex);
    app.marks[QString::fromLatin1(name)] = at;
  };
  if (qEnvironmentVariableIsSet("AM_MEASURE_SHOW")) {
    options.probeShow = [mark = options.mark](QWidget& window) {
      window.ensurePolished();
      mark("polished");
      (void)window.winId();
      mark("native_ready");
    };
  }
  options.record("startup_begin");
#endif
  GuiTranslations translations(options);
  const bool translated = translations.loaded;
  MainWindow window(options);
#ifdef AM_GUI_MEASURE
  return measure(window, clock, qtReady);
#endif
  qint64 readyUs = -1, showUs = -1;
  QObject::connect(&window, &MainWindow::shown, &app, [&] { showUs = clock.nsecsElapsed() / 1000; });
  QObject::connect(&window, &MainWindow::libraryReady, &app, [&] { readyUs = clock.nsecsElapsed() / 1000; });
#else
  MainWindow window;
#endif
#ifdef AM_GUI_CONTAINER
  window.showOnStartup();
#else
  window.show();
#endif
  if (app.arguments().contains(QStringLiteral("--selftest"))) {
#ifdef AM_GUI_CONTAINER
    auto* check = new QTimer(&window);
    QObject::connect(check, &QTimer::timeout, &window, [&] {
      if (!window.ready()) return;
      const auto& config = window.settings();
      if (!translated || !window.hasPanels() || window.registry().all().empty() ||
          window.menuBar()->actions().isEmpty() || !window.findChild<QToolButton*>("decisions") ||
          !window.findChild<QWidget*>("searchText") || !window.findChild<QWidget*>("navigationTree") ||
          !window.findChild<QToolButton*>("facet_tag") || !window.registry().find("search.build") ||
          !window.findChild<QWidget*>("fileList") || !window.findChild<QWidget*>("imageCanvas") ||
          !window.findChild<QWidget*>("assetDetails") || !window.registry().find("asset.new_window") ||
          !window.findChild<QWidget*>("cards") || !window.findChild<QWidget*>("table") ||
          config.location.directory.empty() || (index >= 0 && config.source != "explicit")) {
        std::cerr << "GUI selftest failed\n";
        app.exit(1);
        return;
      }
      std::cout << "selftest=ok panels=5 qm_loaded=1 menu=1 config=1 indicator=1 source="
                << config.source.toStdString() << " path=" << config.displayPath.toStdString()
                << " theme=" << config.data.theme << " safe=" << options.safe
                << " show_us=" << showUs << " library_us=" << readyUs << '\n';
      app.exit(0);  // A probe must not persist its window geometry.
    });
    check->start(10);  // Hypothesis: selftest completion polling, outside the measurements.
#else
    QTimer::singleShot(1000, &window, [&] {
      if (!translated || !window.hasPanels()) {
        std::cerr << "GUI selftest failed\n";
        app.exit(1);
        return;
      }
      std::cout << "selftest=ok panels=3 qm_loaded=1\n";
      app.quit();
    });
#endif
  }
  return app.exec();
}
