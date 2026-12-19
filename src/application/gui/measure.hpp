#pragma once
#include <QApplication>
#include <QElapsedTimer>
#include <QJsonArray>
#include <atomic>

class MainWindow;
class MeasureApplication final : public QApplication {
public:
  using QApplication::QApplication;
  bool notify(QObject*, QEvent*) override;
  QElapsedTimer* clock = nullptr;
  QObject* viewport = nullptr;
  QEvent* firstPaint = nullptr;
  qint64 exitNs = 0;
  QJsonArray events;
  struct FontTrace {
    qint64 startNs = 0, familiesNs = 0;
    std::atomic<qint64> endNs{0};
  } fontTrace;
};

int measure(MainWindow&, const QString&, QElapsedTimer&, qint64);
