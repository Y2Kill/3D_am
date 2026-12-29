#pragma once
#include "am/application/window_owner.hpp"
#include <QObject>

// A per-subscriber Qt endpoint. Connect before returning to the event loop.
// Deleting it unsubscribes without affecting any other consumer.
class JobUpdates final : public QObject {
  Q_OBJECT
 public:
  using QObject::QObject;
 signals:
  void snapshot(std::vector<am::contracts::JobRecord> records);
  void jobEvent(am::jobs::JobEvent event);
  void failed(QString messageId);
 private:
  friend class MainWindow;
  std::shared_ptr<am::application::WindowUpdates> inbox;
  void flush();
};
