#pragma once
#include <QApplication>
#include <QElapsedTimer>
#include <QJsonArray>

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
};

int measure(MainWindow&, const QString&, QElapsedTimer&, qint64);
