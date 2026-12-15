#include "window.hpp"
#include "am/foundation/version.hpp"
#ifdef AM_GUI_CONTAINER
#include "am/application/development.hpp"
#endif
#include <QApplication>
#include <QTimer>
#include <QTranslator>
#include <iostream>
#include <string_view>

int main(int argc, char** argv) {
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
  QApplication app(argc, argv);
  QTranslator english;
  const bool translated = english.load(QStringLiteral(":/i18n/am_gui_en.qm"))
                          && app.installTranslator(&english);
  MainWindow window;
  window.show();
  if (app.arguments().contains(QStringLiteral("--selftest"))) {
    QTimer::singleShot(1000, &window, [&] {
      if (!translated || !window.hasPanels()) {
        std::cerr << "GUI selftest failed\n";
        app.exit(1);
        return;
      }
      std::cout << "selftest=ok panels=3 qm_loaded=1\n";
      app.quit();
    });
  }
  return app.exec();
}
