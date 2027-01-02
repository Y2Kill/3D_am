#pragma once
#include <QTreeWidget>
#include <QPointer>
#include <QTimer>
#include <functional>
#include <memory>
#include <optional>
#include <stop_token>

class Inspector;
class WorkingCopies;
class QDrag;
class QLabel;
class QPushButton;

// Only Files originates a drag. The catalog keeps its own selection behavior.
class FileDrag final : public QTreeWidget {
  Q_OBJECT
 public:
  explicit FileDrag(Inspector*);
  ~FileDrag() override;
  static bool own(const QMimeData*);
  static bool own(const QDropEvent*);
  void cancelDrag();

  // Test receiver replaces the platform loop, never the preparation or MIME data.
  std::function<void(QDrag&,Qt::DropActions)> receiver;
  std::function<void(std::stop_token)> beforePrepare;
  std::optional<std::uintmax_t> availableBytes;
 protected:
  void mousePressEvent(QMouseEvent*) override;
  void mouseMoveEvent(QMouseEvent*) override;
  void mouseReleaseEvent(QMouseEvent*) override;
  bool eventFilter(QObject*,QEvent*) override;
 private:
  struct Batch;
  void begin();
  void finish(const std::shared_ptr<Batch>&);
  void display(QString,bool);
  void releaseGesture();
  void showTip(QPoint);
  Inspector* pane;
  WorkingCopies* copies;
  QPointer<QWidget> bar;
  QLabel *status = nullptr, *tip = nullptr;
  QPushButton* stop = nullptr;
  QTimer hideStatus;
  QPoint origin;
  QPersistentModelIndex pressed;
  bool deferred = false, held = false, pending = false;
  QString caption;
  std::shared_ptr<Batch> batch;
};
