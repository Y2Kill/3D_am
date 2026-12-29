#include <QCoreApplication>
#include <QFile>
#include <QSaveFile>
#include <QDir>
#include <QFileInfo>
#include <QThread>

// Only this helper receives test files as real process arguments.
int main(int argc, char** argv) {
  QCoreApplication app(argc,argv);
  auto args = app.arguments();
  if (args.size() != 2) return 1;
  auto report = qEnvironmentVariable("AM_EDITOR_REPORT");
  if (report.isEmpty()) return 2;
  const auto path = QDir::fromNativeSeparators(args[1]);
  const auto mode = qEnvironmentVariable("AM_EDITOR_MODE");
  if (mode == "rename") {
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write("renamed") != 7 || !file.commit()) return 3;
  } else if (!mode.isEmpty()) {
    QFile file(mode == "new" ? QFileInfo(path).dir().filePath("adjacent.stl") : path);
    if (!file.open(QIODevice::ReadWrite)) return 4;
    const auto data = mode == "same" ? file.readAll() : mode.toUtf8();
    if (!file.resize(0) || !file.seek(0) || file.write(data) != data.size()) return 5;
  }
  QSaveFile result(report);
  if (!result.open(QIODevice::WriteOnly) || result.write(path.toUtf8()) < 0 || !result.commit()) return 6;
  return 0;
}
