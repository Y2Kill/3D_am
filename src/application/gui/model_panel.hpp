#pragma once
#include "model_view.hpp"
#include <QTimer>
#include <atomic>

class QLabel;
class QPushButton;
class QComboBox;
class QToolButton;
class QProgressBar;
class QMenu;
class QAction;

namespace model {
struct Key {
  QString library, asset, file, sha;
  QString identity() const { return library + "/" + asset + "/" + file + "/" + sha; }
  bool operator==(const Key&) const = default;
};
// Only the worker writes percent. The UI polls it while the delayed progress bar is visible.
struct Read {
  std::stop_source cancel;
  std::atomic<int> percent{-1};
  void progress(std::uint64_t bytes, std::uint64_t total);
};
class Loading {
 public:
  ~Loading() { stop(); }
  std::shared_ptr<Read> begin();
  void stop();
  bool current(const std::shared_ptr<Read>& r) const { return active_ && active_ == r; }
  const std::shared_ptr<Read>& active() const { return active_; }
 private:
  std::shared_ptr<Read> active_;
};
}  // namespace model

class ModelPanel final : public QWidget {
  Q_OBJECT
 public:
  explicit ModelPanel(QWidget* parent);
  void reset();
  void remember() { remembered = key; camera = view->camera(); rememberedAxis = view->upAxis(); }
  void orientation(const QString& code, bool reset = false);
  void permissions(const QString& reason, const QString& warning = {});
  const model::Key& selection() const { return key; }
  QString code() const { return axisCode; }
  QString label() const;
  QMenu* axisMenu;
  void leave();
  void cancel();
  void step(int);
  void inherit(const ModelPanel&);
  void addModel(const QString& name, int index, const QString& file);
  void sync(bool hasImage);
  std::shared_ptr<model::Read> select(int index, const model::Key&, bool safe);
  void receive(const std::shared_ptr<model::Read>&, model::Scene, const QString& error);
  ModelView* view;
  QWidget* modes;
  QComboBox* models;
  QPushButton* showModel;
  int lastImage = -1;
 signals:
  void choose(int);
  void pictures();
  void firstFrame();
  void loadingChanged(bool loadingModel);
  void turn(QString code);
  void saveAxis(bool all);
 private:
  void message(QString);
  void stop();
  void tick();
  model::Loading loading;
  model::Key key, remembered;
  am::geometry::Camera camera{};
  am::geometry::UpAxis rememberedAxis = am::geometry::UpAxis::z;
  QString axisCode;
  QToolButton* up;
  QAction *saveOne, *saveAll, *blocked;
  QLabel* warning;
  QToolButton *two, *three, *previous, *next;
  QWidget* activity;
  QProgressBar* progress;
  QLabel *status, *dimensions, *position;
  QPushButton* fit;
  QTimer timer;
};
