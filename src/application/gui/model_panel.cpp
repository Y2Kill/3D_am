#include "model_panel.hpp"
#include "inspector.hpp"
#include "window_rules.hpp"
#include <QActionGroup>

#include <QBoxLayout>
#include <QResizeEvent>
#include <QAction>
#include <QMenu>
#include <array>
#include <cstddef>
#include <QComboBox>
#include <QLabel>
#include <QTextDocument>
#include <algorithm>
#include <QLocale>
#include <QProgressBar>
#include <QPushButton>
#include <QToolButton>

namespace model {
void Read::progress(std::uint64_t bytes, std::uint64_t total) {
  if (total) percent.store(int(100.0 * double(bytes) / double(total)), std::memory_order_relaxed);
}
std::shared_ptr<Read> Loading::begin() {
  stop();
  active_ = std::make_shared<Read>();
  return active_;
}
void Loading::stop() {
  if (active_) active_->cancel.request_stop();
  active_.reset();
}
}  // namespace model

namespace {
// Dock layouts ask for a minimum size without supplying a width. Keep
// the wrapped lines visible even when the column is at its minimum.
class ModelDimensions final : public QLabel {
 public:
  using QLabel::QLabel;
  QSize minimumSizeHint() const override {
    auto hint = QLabel::minimumSizeHint();
    if (width() > 0) hint.setHeight(heightForWidth(width()));
    return hint;
  }
 protected:
  void resizeEvent(QResizeEvent* event) override {
    QLabel::resizeEvent(event);
    if (event->size().width() != event->oldSize().width()) updateGeometry();
  }
};

template<class T>
T* named(T* w, const QString& id, const QString& name) {
  w->setObjectName(id);
  w->setAccessibleName(name);
  w->setToolTip(name);
  return w;
}
QHBoxLayout* row(QWidget* w) {
  auto* layout = new QHBoxLayout(w);
  layout->setContentsMargins(0,0,0,0);
  layout->setSpacing(2);
  return layout;
}
}

ModelPanel::ModelPanel(QWidget* parent) : QWidget(parent) {
  setObjectName("modelPanel");
  modes = new QWidget(parent);
  auto* tabs = row(modes);
  tabs->setSpacing(0);
  two = named(new rules::ToggleButton(modes), "mode2D", tr("Show images"));
  three = named(new rules::ToggleButton(modes), "mode3D", tr("Show 3D models"));
  two->setText(tr("2D"));
  three->setText(tr("3D"));
  for (auto* button : {two, three}) {
    button->setCheckable(true);
    button->setAutoExclusive(true);
    button->setFocusPolicy(Qt::StrongFocus);
    tabs->addWidget(button);
  }

  showModel = named(new QPushButton(tr("Show 3D"), parent), "showModel", tr("Show the first 3D model"));
  connect(two, &QToolButton::clicked, this, &ModelPanel::pictures);
  connect(three, &QToolButton::clicked, this, [this] { step(0); });
  connect(showModel, &QPushButton::clicked, this, [this] { step(0); });
  auto* layout = new QVBoxLayout(this);
  layout->setContentsMargins(0,0,0,0);
  layout->setSpacing(2);
  view = new ModelView(this);
  layout->addWidget(view, 1);
  status = new QLabel(this);
  status->setObjectName("modelStatus");
  status->setTextFormat(Qt::PlainText);
  status->setAlignment(Qt::AlignCenter);
  status->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
  status->setWordWrap(true);
  layout->addWidget(status, 1);
  activity = new QWidget(this);
  auto* bar = row(activity);
  progress = named(new QProgressBar(activity), "modelProgress", tr("Loading model"));
  progress->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
  auto* cancelButton = named(new QPushButton(tr("Cancel"), activity), "cancelModel", tr("Cancel loading the model"));
  bar->addWidget(progress, 1);
  bar->addWidget(cancelButton);
  layout->addWidget(activity);
  dimensions = new ModelDimensions(this);
  dimensions->setObjectName("modelDimensions");
  dimensions->setTextFormat(Qt::PlainText);
  dimensions->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
  dimensions->setWordWrap(true);

  warning = new QLabel(this);
  warning->setObjectName("modelAxisWarning");
  warning->setTextFormat(Qt::PlainText);
  warning->setWordWrap(true);
  warning->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
  warning->hide();

  auto* controls = new QWidget(this);

  previous = named(new QToolButton(controls), "previousModel", tr("Previous model"));
  previous->setArrowType(Qt::LeftArrow);
  next = named(new QToolButton(controls), "nextModel", tr("Next model"));
  next->setArrowType(Qt::RightArrow);
  for (auto* button : {previous, next}) {
    button->setFocusPolicy(Qt::StrongFocus);
  }
  models = named(previewSelector(controls,previous,next), "models", tr("Models"));
  layout->addWidget(controls);
  layout->addWidget(dimensions);
  layout->addWidget(warning);
  actions = new QWidget(parent);
  auto* nav = row(actions);
  up = named(new QToolButton(actions), "modelUp", tr("Model up axis"));
  up->setFocusPolicy(Qt::StrongFocus);
  up->setPopupMode(QToolButton::InstantPopup);
  axisMenu = new QMenu(up);
  axisMenu->setObjectName("modelAxisMenu");
  up->setMenu(axisMenu);
  nav->addWidget(up);
  auto* axes = new QActionGroup(axisMenu);
  for (const auto& code : {QStringLiteral("z"),QStringLiteral("y"),QStringLiteral("x")}) {
    auto* action = axisMenu->addAction(tr("%1 Up").arg(code.toUpper()),this,[this,code] { emit turn(code); });
    axes->addAction(action);
    action->setData(code);
    action->setCheckable(true);
  }
  axisMenu->addSeparator();
  auto* flip = axisMenu->addAction(tr("Upside Down"),this,[this] {
    emit turn(axisCode.startsWith("neg_") ? axisCode.right(1) : "neg_" + axisCode);
  });
  flip->setCheckable(true);
  flip->setData("neg");
  axisMenu->addSeparator();
  saveOne = axisMenu->addAction(tr("Save for This Model"),this,[this] { emit saveAxis(false); });
  saveAll = axisMenu->addAction(tr("Save for All Models in Asset…"),this,[this] { emit saveAxis(true); });
  blocked = axisMenu->addAction(QString{});
  blocked->setEnabled(false);
  blocked->setVisible(false);
  orientation("z");
  up->setEnabled(false);
  fit = named(new QToolButton(actions), "fitModel", tr("Fit the model in the view"));
  fit->setText(tr("Fit"));
  fit->setFocusPolicy(Qt::StrongFocus);
  nav->addWidget(fit);
  connect(fit, &QToolButton::clicked, view, &ModelView::fit);
  connect(models, &QComboBox::activated, this, [this] { step(0); });
  connect(previous, &QToolButton::clicked, this, [this] { step(-1); });
  connect(next, &QToolButton::clicked, this, [this] { step(1); });
  connect(cancelButton, &QPushButton::clicked, this, &ModelPanel::cancel);
  connect(view, &ModelView::failed, this, &ModelPanel::message);
  connect(view, &ModelView::rendered, this, [this] {
    if (loading.active()) {
      stop();
      emit firstFrame();
    }
  });
  connect(&timer, &QTimer::timeout, this, &ModelPanel::tick);
  reset();
}
QString ModelPanel::label() const {
  return (axisCode.startsWith("neg_") ? "-" : "") + axisCode.right(1).toUpper();
}
void ModelPanel::orientation(const QString& code, bool reset) {
  const auto axis = model::axisFromCode(code.toStdString());
  if (reset || view->upAxis() != axis) view->setUpAxis(axis);
  axisCode = code;
  const auto title = tr("Up: %1").arg(label());
  up->setText(title);
  up->setAccessibleName(title);
  axisMenu->setTitle(title);
  for (auto* item : axisMenu->actions())
    if (item->isCheckable())
      item->setChecked(item->data() == "neg" ? code.startsWith("neg_") : item->data() == code.right(1));
}
void ModelPanel::permissions(const QString& reason, const QString& notice) {
  blocked->setText(reason);
  blocked->setVisible(!reason.isEmpty());
  saveOne->setEnabled(reason.isEmpty());
  saveAll->setEnabled(reason.isEmpty());
  up->setAccessibleDescription(notice + " " + reason);
  up->setToolTip(reason.isEmpty() ? tr("Model up axis") : reason);
  warning->setText(notice);
  warning->setVisible(!notice.isEmpty() && fit->isEnabled());
}
void ModelPanel::stop() {
  const bool running = bool(loading.active());
  loading.stop();
  if (running) emit loadingChanged(false);
  timer.stop();
  activity->hide();
}
void ModelPanel::cancel() {
  if (!loading.active()) return;
  view->setScene({});
  message(tr("Model loading cancelled."));
}
void ModelPanel::message(QString text) {
  stop();
  up->setEnabled(false);
  warning->hide();
  fit->setEnabled(false);
  view->hide();
  status->setText(text);
  status->show();
}
void ModelPanel::tick() {
  if (!loading.active()) return;
  const auto percent = loading.active()->percent.load(std::memory_order_relaxed);
  progress->setRange(0, percent < 0 || percent == 100 ? 0 : 100);
  progress->setValue(std::max(0, percent));
  activity->show();
  if (timer.interval() != 100) timer.start(100);  // Hypothesis: UI update interval.
}
void ModelPanel::reset() {
  leave();
  key = {};
  view->setScene({});
  models->clear();
  lastImage = -1;
  showModel->hide();
  modes->hide();
}
void ModelPanel::leave() {
  stop();
  hide();
  actions->hide();
  two->setChecked(true);
}
void ModelPanel::sync(bool hasImage) {
  modes->setVisible(models->count() && hasImage);
  showModel->setVisible(models->count() && !hasImage && isHidden());
}
void ModelPanel::step(int delta) {
  const int index = models->currentIndex() + delta;
  if (index >= 0 && index < models->count()) emit choose(models->itemData(index).toInt());
}
void ModelPanel::addModel(const QString& name, int index, const QString& file) {
  models->addItem(name, index);
  // A viewer opened on an image may already own a previously displayed mesh.
  if (file == key.file) models->setCurrentIndex(models->count() - 1);
}
void ModelPanel::inherit(const ModelPanel& other) {
  lastImage = other.lastImage;
  if (other.view->scene()) {
    key = other.key;
    orientation(other.code());
    view->setScene(other.view->scene(), other.view->camera());
  }
}
std::shared_ptr<model::Read> ModelPanel::select(int index, const model::Key& selection, bool safe) {
  stop();
  const int at = models->findData(index);
  models->setCurrentIndex(at);
  models->setToolTip(Qt::convertFromPlainText(models->currentText()));
  const int count = models->count();
  models->setAccessibleDescription(tr("%1 of %2").arg(at + 1).arg(count));
  if ((at == 0 && previous->hasFocus()) || (at + 1 == count && next->hasFocus())) models->setFocus();
  previous->setEnabled(at > 0);
  next->setEnabled(at + 1 < count);
  three->setChecked(true);
  showModel->hide();
  up->setEnabled(false);
  warning->hide();
  fit->setEnabled(false);
  status->hide();
  dimensions->hide();
  if (selection != key) view->setScene({});
  key = selection;
  show();
  actions->show();
  if (safe) {
    message(tr("3D view is off in safe mode."));
    return {};
  }
  view->show();
  auto request = loading.begin();
  emit loadingChanged(true);
  timer.start(250);  // Hypothesis: avoid a progress flash for quick reads.
  if (view->scene()) {
    receive(request, view->scene(), {});
    return {};
  }
  return request;
}
void ModelPanel::receive(const std::shared_ptr<model::Read>& request, model::Scene mesh, const QString& error) {
  if (!loading.current(request)) return;
  if (!error.isEmpty() || !mesh) return message(error.isEmpty() ? tr("Cannot read model.") : error);
  const auto& bounds = mesh->bounds;
  const QLocale locale;
  const auto length = [&](int axis) {
    const auto value = bounds.extent(axis);
    return value > 0 && value < 0.1 ? locale.toString(value, 'g', 3) : locale.toString(value, 'f', 1);
  };
  const auto count = qulonglong(mesh->triangles());
  const auto triangles = count == 1 ? tr("1 triangle") : tr("%1 triangles").arg(locale.toString(count));
  dimensions->setToolTip(mesh->units_known ? QString{} : tr("This file does not specify units. Millimeters are assumed."));
  const auto format = mesh->units_known ? tr("%1 × %2 × %3 mm · %4") : tr("%1 × %2 × %3 mm (assumed) · %4");
  dimensions->setText(format.arg(length(0), length(1), length(2), triangles));
  dimensions->show();
  fit->setEnabled(true);
  up->setEnabled(true);
  warning->setVisible(!warning->text().isEmpty());
  if (view->scene() != mesh) {
    if (remembered == key && rememberedAxis == view->upAxis()) view->setScene(std::move(mesh), camera);
    else view->setScene(std::move(mesh));
  } else if (view->isVisible()) stop();
  remembered = {};
}
