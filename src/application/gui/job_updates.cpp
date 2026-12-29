#include "job_updates.hpp"
#include "window.hpp"

#include <QApplication>
#include <QPointer>

JobUpdates* MainWindow::observeJobs() {
  if (!owner || !hasLibrary() || closed) return nullptr;
  auto* receiver = new JobUpdates(this);
  QPointer<JobUpdates> guard(receiver);
  libraryWorker.start([guard, source = owner] {
    auto subscribed = source->subscribe([guard] {
      QMetaObject::invokeMethod(qApp, [guard] {
        if (guard) guard->flush();
      }, Qt::QueuedConnection);
    });
    QMetaObject::invokeMethod(qApp, [guard, subscribed = std::move(subscribed)]() mutable {
      if (!guard) return;
      if (!subscribed) {
        emit guard->failed(QString::fromStdString(subscribed.error().message_id));
        return;
      }
      // A wake may already have arrived. Keep the inbox detached until
      // snapshot handlers (including any nested event loop) have returned.
      emit guard->snapshot(std::move((*subscribed)->snapshot));
      if (!guard) return;
      guard->inbox = std::move(*subscribed);
      guard->flush();
    }, Qt::QueuedConnection);
  });
  return receiver;
}

void JobUpdates::flush() {
  if (!inbox) return;
  QPointer<JobUpdates> guard(this);
  auto source = std::move(inbox);
  for (;;) {
    auto events = source->drain();
    if (events.empty()) break;
    for (auto& event : events) {
      emit jobEvent(std::move(event));
      if (!guard) return;
    }
  }
  inbox = std::move(source);
}
