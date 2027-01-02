#include "icons.hpp"
#include "window_rules.hpp"

#include "job_center.hpp"
#include "import_dialog.hpp"
#include "bulk_controller.hpp"
#include "draft_queue.hpp"
#include "am/services/axis_jobs.hpp"
#include "file_actions.hpp"
#include "separate_window.hpp"
#include <QApplication>
#include <QButtonGroup>
#include <QGroupBox>
#include <QCheckBox>
#include <QClipboard>
#include <QDateTime>
#include <QDesktopServices>
#include <QDialogButtonBox>
#include <QDir>
#include <QDockWidget>
#include <QHeaderView>
#include <QHideEvent>
#include <QJsonArray>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QPainter>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QResizeEvent>
#include <QScrollArea>
#include <QScrollBar>
#include <QShortcut>
#include <QSplitter>
#include <QStatusBar>
#include <QStyle>
#include <QStyledItemDelegate>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>
#include <tuple>

#include "asset_model.hpp"
#include "catalog.hpp"
#include "search.hpp"
#include "translations.hpp"
#include "window.hpp"

QString localTime(const QString& iso, bool full) {
  const auto date = QDateTime::fromString(iso, Qt::ISODate).toLocalTime();
  if (!date.isValid()) return iso;
  const QLocale locale;
  if (!full) return locale.toString(date, QLocale::ShortFormat);
  return locale.toString(date.date(), QLocale::LongFormat) + " " + locale.toString(date.time(), "HH:mm:ss");
}

namespace {
using State = am::contracts::JobState;
void paintProgress(QPainter& painter, QRect track, int value, const rules::ProgressColors& colors) {
  if (track.isEmpty()) return;
  painter.fillRect(track, colors.track);
  if (value <= 0) return;
  track.setWidth(std::max(1, track.width() * value / 100));
  painter.fillRect(track, colors.fill);
}

// Keep Qt's busy animation and accessible value. A scan sits on Window, outside the tree.
class ScanMeter final : public QProgressBar {
  void paintEvent(QPaintEvent* event) override {
    if (maximum() == 0) return QProgressBar::paintEvent(event);
    auto colors = palette();
    colors.setColor(QPalette::Accent, rules::accent(colors));
    colors.setColor(QPalette::Base, colors.window().color());
    QPainter painter(this);
    paintProgress(painter, rect(), value(), rules::progressColors(colors, false, false));
  }
};

// Draw the bar below the label so selection and both palettes keep their
// normal text contrast. No per-row widget is needed for large histories.
class ProgressDelegate final : public QStyledItemDelegate {
 public:
  using QStyledItemDelegate::QStyledItemDelegate;
  QSize sizeHint(const QStyleOptionViewItem& opt, const QModelIndex& index) const override {
    return QStyledItemDelegate::sizeHint(opt, index) + QSize(10, 7);
  }
  void paint(QPainter* painter, const QStyleOptionViewItem& opt, const QModelIndex& index) const override {
    QStyledItemDelegate::paint(painter, opt, index);
    const int value = index.data(Qt::UserRole).toInt();
    if (value < 0) return;
    const auto track = opt.rect.adjusted(4, opt.rect.height() - 5, -4, -1);
    const auto colors = rules::progressColors(opt.palette, opt.state & QStyle::State_Selected,
                                              opt.features & QStyleOptionViewItem::Alternate);
    paintProgress(*painter, track, value, colors);
  }
};

void jobColumns(QTreeWidget* view) {
  auto* header = view->header();
  header->setStretchLastSection(false);
  header->setSectionResizeMode(QHeaderView::ResizeToContents);
  header->setSectionResizeMode(0, QHeaderView::Stretch);
  header->setMinimumSectionSize(80);
  view->setItemDelegateForColumn(1, new ProgressDelegate(view));
}

QString text(const std::string& value) { return QString::fromStdString(value); }
QString when(const std::optional<std::string>& s, bool full = false) {
  if (!s) return QStringLiteral("—");
  return localTime(text(*s), full);
}
QString label(State state) {
  switch (state) {
    case State::queued:
      return JobCenter::tr("Queued");
    case State::running:
      return JobCenter::tr("Running");
    case State::paused:
      return JobCenter::tr("Paused");
    case State::needs_decision:
      return JobCenter::tr("Needs an answer");
    case State::waiting_resources:
      return JobCenter::tr("Waiting for resources");
    case State::resource_error:
      return JobCenter::tr("Resource error");
    case State::cannot_continue_safely:
      return JobCenter::tr("Cannot continue safely");
    case State::failed:
      return JobCenter::tr("Failed");
    case State::succeeded:
      return JobCenter::tr("Succeeded");
    case State::cancelled:
      return JobCenter::tr("Cancelled");
  }
  return {};
}
QString answerLabel(const QString& kind, const QString& option) {
  if (kind == "am.import.run.asset_in_trash" || kind == "am.import.run.ready_conflict" ||
      kind == "am.import.run.child_decision") {
    if (option == "retry") return JobCenter::tr("Retry");
    if (option == "skip") return JobCenter::tr("Skip");
  }
  return option;
}
bool sameRows(const JobSnapshot& current, const JobSnapshot& fresh) {
  if (current.assets.labels != fresh.assets.labels) return false;
  if (current.order != fresh.order || current.entries.size() != fresh.entries.size()) return false;
  auto values = [](const JobRow& row) {
    const auto& j = row.job;
    return std::tie(j.job_id, j.type, j.params_json, j.parent_id, j.state, j.priority, j.position, j.attempt,
                    j.decision_json,
                    j.result_json, j.error_json, j.created_at, j.started_at, j.finished_at, row.title, row.source,
                    row.decision, row.warnings);
  };
  for (auto it = fresh.entries.cbegin(); it != fresh.entries.cend(); ++it) {
    const auto now = current.entries.constFind(it.key());
    if (now == current.entries.cend() || values(*now) != values(*it)) return false;
  }
  return true;
}
State iconState(const JobRow& row) {
  if (row.job.state == State::succeeded && row.attention)
    return State::resource_error;  // Warning symbol. The stored job state remains succeeded.
  return row.job.state;
}
QIcon makeSymbol(State s) {
  using icons::Name;
  switch (s) {
    case State::paused: return icons::get(Name::Pause);
    case State::running: return icons::get(Name::Play);
    case State::queued: return icons::get(Name::Clock);
    case State::succeeded: return icons::get(Name::CircleCheck);
    case State::cancelled: return icons::get(Name::Ban);
    case State::needs_decision: return icons::get(Name::CircleHelp);
    case State::failed: return icons::get(Name::CircleX);
    default: return icons::get(Name::TriangleAlert);
  }
}
// A nested layout may give a wrapped label only its one-line minimum.
// Reserve its actual height before the details pane decides to scroll.
class JobLabel final : public QLabel {
 public:
  using QLabel::QLabel;

 protected:
  void resizeEvent(QResizeEvent* event) override {
    QLabel::resizeEvent(event);
    if (wordWrap() && width() > 0) {
      const auto h = heightForWidth(width());
      if (h > 0 && minimumHeight() != h) setMinimumHeight(h);
    }
  }
};
QLabel* line(QVBoxLayout* layout, QString s, bool bold = false) {
  auto* l = new JobLabel(s);
  l->setTextFormat(Qt::PlainText);
  l->setAlignment(Qt::AlignLeft | Qt::AlignTop);
  l->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
  l->setWordWrap(true);
  auto font = l->font();
  font.setBold(bold);
  l->setFont(font);
  layout->addWidget(l);
  l->setTextInteractionFlags(Qt::TextSelectableByMouse);
  return l;
}
// Keep each command at its natural width even in a narrow splitter.
class ButtonRows final : public QWidget {
 public:
  void addWidget(QAbstractButton* button) {
    button->setParent(this);
    buttons.append(button);
  }
  bool hasHeightForWidth() const override { return true; }
  int heightForWidth(int width) const override { return arrange(width, false); }
  QSize sizeHint() const override { return {minimumSizeHint().width(), heightForWidth(width())}; }
  QSize minimumSizeHint() const override {
    QSize result;
    for (auto* button : buttons) result = result.expandedTo(button->sizeHint());
    return result;
  }
  bool empty() const { return buttons.empty(); }
 protected:
  void resizeEvent(QResizeEvent*) override {
    // Reserve every wrapped line, including when this is the only visible
    // widget in a details panel aligned to the top of the scroll area.
    const int h = arrange(width(), true);
    if (minimumHeight() != h || maximumHeight() != h) setFixedHeight(h);
  }
 private:
  QList<QAbstractButton*> buttons;
  int arrange(int available, bool place) const {
    int x = 0, y = 0, height = 0;
    for (auto* button : buttons) {
      const auto size = button->sizeHint();
      if (x && x + size.width() > available) {
        y += height + rules::gap;
        x = height = 0;
      }
      if (place) button->setGeometry(QRect(QPoint(x, y), size));
      height = std::max(height, size.height());
      x += size.width() + rules::gap;
    }
    return y + height;
  }
};
constexpr int pageSize = 100;  // Presentation hypothesis, not a storage limit.
}  // namespace
// Scans have no JobID. Keep pagination, selection and batch commands independent.
class ScanRow final : public QWidget {
 public:
  QLabel *heading, *detail;
  QPushButton *showPlan, *cancel;
  QProgressBar* bar;
  bool present = false;

  explicit ScanRow(QWidget* parent) : QWidget(parent) {
    setObjectName("importScanRow");
    auto* layout = new QHBoxLayout(this);
    rules::applySpacing(layout, 0);
    auto* labels = new QVBoxLayout;
    labels->setSpacing(1);
    layout->addLayout(labels, 1);
    heading = line(labels, {}, true);
    heading->setObjectName("scanHeading");
    detail = line(labels, {});
    detail->setObjectName("scanDetail");
    bar = new ScanMeter;
    bar->setObjectName("scanMeter");
    bar->setAccessibleName(JobCenter::tr("Import scan progress"));
    bar->setTextVisible(false);
    bar->setFixedHeight(4);
    labels->addWidget(bar);
    showPlan = new QPushButton;
    showPlan->setObjectName("showImportScan");
    cancel = new QPushButton(JobCenter::tr("Cancel"));
    cancel->setObjectName("stopImportScan");
    cancel->setAccessibleName(JobCenter::tr("Cancel import scan"));
    for (auto* button : {showPlan, cancel}) {
      layout->addWidget(button);
      button->setAutoDefault(false);
    }
    hide();
  }
  void display(const ImportActivity& state) {
    present = !state.title.isEmpty();
    if (!present) {
      hide();
      return;
    }
    heading->setText(state.title);
    const auto value = state.percent < 0 ? state.details : state.details + " · " + QString::number(state.percent) + "%";
    detail->setText(value);
    setAccessibleName(state.title + " · " + value);
    setToolTip(state.hint.toHtmlEscaped());
    showPlan->setText(state.action);
    showPlan->setAccessibleName(state.action + " " + state.title);
    if (!state.cancellable && cancel->hasFocus()) showPlan->setFocus();
    cancel->setVisible(state.cancellable);
    bar->setVisible(state.cancellable);
    if (state.percent < 0) bar->setRange(0, 0);
    else {
      bar->setRange(0, 100);
      bar->setValue(state.percent);
    }
  }
};

JobCenter::JobCenter(MainWindow* parent) : QDialog(parent, Qt::Window), window(parent) {
  setObjectName("jobCenter");
  setWindowTitle(tr("Job Center"));

  resize(1000, 680);
  commands.setMaxThreadCount(1);
  auto* main = new QVBoxLayout(this);
  rules::applySpacing(main);
  auto* tools = new QHBoxLayout;
  auto* strip = new QWidget;
  strip->setObjectName("jobFilters");
  auto* row = new QHBoxLayout(strip);
  rules::applySpacing(row, 0);
  row->setSpacing(0);
  filters = new QButtonGroup(this);
  filterLabels = {tr("All"), tr("Active"), tr("Needs an Answer"), tr("Problems"), tr("History")};
  for (int i = 0; i < filterLabels.size(); ++i) {
    auto* button = new rules::ToggleButton;
    button->setCheckable(true);
    button->setText(filterLabels[i]);
    button->setObjectName("jobFilter" + QString::number(i));
    filters->addButton(button, i);
    row->addWidget(button);
  }
  filters->button(0)->setChecked(true);
  tools->addWidget(strip);
  search = new QLineEdit;
  search->setObjectName("jobSearch");
  search->setPlaceholderText(tr("Search jobs, sources and assets"));
  search->setAccessibleName(search->placeholderText());
  search->setClearButtonEnabled(true);
  if (auto* clearButton = search->findChild<QToolButton*>()) clearButton->setAccessibleName(tr("Clear search"));
  auto* shortcut = new QShortcut(QKeySequence::Find, this);
  connect(shortcut, &QShortcut::activated, this, [this] {
    search->setFocus();
    search->selectAll();
  });
  tools->addWidget(search, 1);
  older = new QCheckBox(tr("Show Older Imports"));
  older->hide();
  tools->addWidget(older);
  clear = new QPushButton(tr("Clear Finished…"));
  clear->setObjectName("clearJobs");
  clear->setAutoDefault(false);  // Enter in the search field must not clear the history.
  connect(clear, &QPushButton::clicked, this, &JobCenter::clearFinished);
  search->setMinimumWidth(100);
  main->addLayout(tools);
  notice = line(main, {});
  notice->setObjectName("jobNotice");
  notice->hide();
  centerScan = new ScanRow(this);
  main->addWidget(centerScan);
  auto* body = new QHBoxLayout;
  auto* split = new QSplitter;
  split->setChildrenCollapsible(false);
  body->addWidget(split, 1);
  tree = new QTreeWidget;
  tree->setObjectName("jobTable");
  tree->setAccessibleName(tr("Jobs"));
  tree->setHeaderLabels({tr("Job"), tr("State"), tr("Started")});
  emptyTable = rules::emptyHint(tree->viewport(), tr("No jobs match. Change the filters or search."));
  tree->setSelectionMode(QAbstractItemView::ExtendedSelection);
  tree->setContextMenuPolicy(Qt::CustomContextMenu);
  connect(tree, &QWidget::customContextMenuRequested, this, [this](QPoint p) { contextActions(tree, p); });
  auto* selectAll = new QShortcut(QKeySequence::SelectAll, tree);
  selectAll->setContext(Qt::WidgetShortcut);
  connect(selectAll, &QShortcut::activated, this, [this] {
    more(static_cast<int>(visible.size()));
    tree->selectAll();
  });
  tree->setUniformRowHeights(true);
  tree->setAlternatingRowColors(true);
  jobColumns(tree);
  tree->setIndentation(14);
  tree->setMinimumWidth(185);
  split->addWidget(tree);
  auto* scroll = new QScrollArea;
  scroll->setAccessibleName(tr("Job details"));
  scroll->setWidgetResizable(true);
  scroll->setMinimumWidth(218);
  scroll->setObjectName("jobDetails");
  auto* panel = new QWidget;
  details = new QVBoxLayout(panel);
  details->setAlignment(Qt::AlignTop);
  rules::applySpacing(details, rules::gap);
  heading = line(details, tr("Select a job"), true);
  heading->setObjectName("jobHeading");
  progressText = line(details, {});
  progressText->setObjectName("jobProgressText");
  progress = new QProgressBar;
  progress->setAccessibleName(tr("Job progress"));
  progress->setTextVisible(false);
  progress->setMaximumHeight(10);
  details->addWidget(progress);
  scroll->setWidget(panel);
  split->addWidget(scroll);
  split->setSizes({620, 365});
  main->addLayout(body, 1);
  QWidget::setTabOrder(centerScan->showPlan, centerScan->cancel);
  QWidget::setTabOrder(centerScan->cancel, tree);
  batchNotice = line(main, {});
  batchNotice->setObjectName("jobBatchResult");
  batchNotice->hide();
  auto* footer = new QHBoxLayout;
  main->addLayout(footer);
  footer->addWidget(clear);
  count = new QLabel;
  footer->addWidget(count);
  footer->addStretch();
  auto* closeButton = new QPushButton(tr("Close"));
  closeButton->setAutoDefault(false);
  footer->addWidget(closeButton);
  connect(closeButton, &QPushButton::clicked, this, &QDialog::close);
  count->setObjectName("jobCount");
  connect(filters, &QButtonGroup::idClicked, this, [this] { fill(); });
  connect(search, &QLineEdit::textChanged, this, [this] { fill(); });
  connect(older, &QCheckBox::toggled, this, [this] { fill(); });
  connect(tree, &QTreeWidget::itemSelectionChanged, this, [this] { describe(); });

  auto* bar = tree->verticalScrollBar();
  connect(bar, &QScrollBar::valueChanged, this, [this, bar](int v) {
    if (v && v >= bar->maximum() - 1) more(tree->topLevelItemCount() + pageSize);
  });
  scheduleTimer.setInterval(std::chrono::minutes(1));
  scheduleTimer.setObjectName("backupTimer");
  connect(&scheduleTimer, &QTimer::timeout, this, &JobCenter::pollBackup);
  connect(window, &MainWindow::libraryReady, this, [this] {
    scheduleTimer.start();
    QTimer::singleShot(0, this, &JobCenter::pollBackup);
  });
  repaintJobs.setSingleShot(true);
  connect(&repaintJobs, &QTimer::timeout, this, &JobCenter::refreshRows);
}

void JobCenter::reset() {
  scheduleTimer.stop();
  batchNotice->hide();
  checkingBackup = false;
  windowReady = false;
  starting = again = false;
  foreign = false;
  for (auto* dialog : findChildren<QDialog*>("jobTechnical")) dialog->close();
  if (auto* open = window->findChild<QPushButton*>("openJobCenter")) open->setEnabled(false);
  hide();
  delete updates;
  updates = nullptr;
  rows = {};
  submittedNames.clear();
  setImportActivity({});
  lastEvent.clear();
  pending = false;
  repaintJobs.stop();
  refreshRows();
}
QIcon JobCenter::symbol(State state) {
  auto it = symbols.constFind(state);
  if (it != symbols.cend()) return *it;
  return *symbols.insert(state, makeSymbol(state));
}

void JobCenter::hideEvent(QHideEvent* e) {
  if (!window->options.safe && !window->closed && window->config.canSave(File::ui) &&
      !window->config.problems.contains(File::ui)) {
    window->config.data.job_geometry = saveGeometry().toBase64().toStdString();
    window->save(File::ui);
  }
  QDialog::hideEvent(e);
}
void JobCenter::retainName(JobRow& row, const JobRow* previous) const {
  if (row.job.type != "import.asset") return;
  const auto run = submittedNames.constFind(text(row.job.parent_id.value_or("")));
  const auto name = run == submittedNames.cend() ? QString{} : run->value(row.params["candidate_id"].toString());
  if (!name.isEmpty()) row.title = row.source = name;
  else if (previous && previous->title != tr("Asset") && row.title == tr("Asset")) {
    row.title = previous->title;
    row.source = previous->source;
  }
}
void JobCenter::apply(const Snapshot& snap, bool poll) {
  if (!snap.locked || !snap.ownLock) foreign = snap.locked;
  const auto reason = window->options.safe ? tr("Safe mode. Jobs are read-only.")
                      : snap.readOnly      ? tr("This library is read-only.")
                      : foreign
                          ? tr("Another process owns this library. Job controls are disabled.")
                          : QString{};
  auto fresh = snap.jobs ? *snap.jobs : rows;
  // A poll starts on the GUI thread before the reader enters SQLite.
  // Retain newer events, including jobs absent from the older snapshot.
  if (poll && snap.jobRevision && *snap.jobRevision < eventNumber) {
    for (const auto& id : std::as_const(rows.order)) {
      if (lastEvent.value(id) <= *snap.jobRevision) continue;
      if (!fresh.entries.contains(id)) fresh.order.append(id);
      fresh.entries.insert(id, rows.entries.value(id));
    }
  }
  // Avoid detaching a shared history on every poll. Resolve only missing names.
  QStringList unresolved;
  for (auto it = fresh.entries.cbegin(); it != fresh.entries.cend(); ++it)
    if (it->job.type == "import.asset" && it->title == tr("Asset") &&
        (submittedNames.contains(text(it->job.parent_id.value_or(""))) ||
         (rows.entries.contains(it.key()) && rows.entries.constFind(it.key())->title != it->title)))
      unresolved << it.key();
  for (const auto& id : unresolved) {
    const auto previous = rows.entries.constFind(id);
    retainName(fresh.entries[id], previous == rows.entries.cend() ? nullptr : &*previous);
  }
  if (poll) {
    const auto& old = rows.schedule;
    const auto& next = fresh.schedule;
    const bool changed = bool(old) != bool(next) || (old && next &&
        std::tie(old->to, old->interval_seconds, old->include_trash, old->verify_source, old->last_run,
                 old->last_success, old->last_failure, old->last_outcome, old->last_error) !=
        std::tie(next->to, next->interval_seconds, next->include_trash, next->verify_source, next->last_run,
                 next->last_success, next->last_failure, next->last_outcome, next->last_error));
    rows.schedule = next;
    if (changed) emit activityChanged();
  }
  if (poll && windowReady == window->hasLibrary() && blocked == reason && sameRows(rows, fresh)) {
    // A progress-only poll must leave selections and open menus intact.
    for (auto it = fresh.entries.cbegin(); it != fresh.entries.cend(); ++it) {
      if (it->job.state != State::running) continue;
      auto& old = rows.entries[it.key()].job.progress;
      const auto& next = it->job.progress;
      if (old.done == next.done && old.total == next.total && old.unit == next.unit && old.stage == next.stage) continue;
      old = next;
      updateProgress(it.key());
      emit activityChanged();
    }
    return;
  }
  windowReady = window->hasLibrary();
  blocked = reason;
  // A poll requested by dispatch can arrive just after the empty preview.
  // Keep its explanation until the next eligible job or a change of library.
  if (!poll || !blocked.isEmpty() || notice->text() != tr("There are no finished jobs to clear.")) {
    notice->setText(blocked);
    notice->setVisible(!blocked.isEmpty());
  }
  for (auto it = fresh.entries.begin(); it != fresh.entries.end(); ++it) {
    auto last = rows.entries.constFind(it.key());
    if (last != rows.entries.cend() && it->job.state == State::running && it->job.attempt == last->job.attempt)
      it->rate = last->rate;
  }
  lastEvent.removeIf([&](auto it) { return !fresh.entries.contains(it.key()); });
  rows = std::move(fresh);
  if (!poll) {
    if (!window->options.safe && !window->config.data.job_geometry.empty())
      restoreGeometry(QByteArray::fromBase64(QByteArray::fromStdString(window->config.data.job_geometry)));
    updates = window->observeJobs();
    if (updates) {
      connect(updates, &JobUpdates::jobEvent, this, &JobCenter::receive);
      connect(updates, &JobUpdates::snapshot, this, [this](const auto& initial) {
        for (const auto& job : initial) {
          const auto id = text(job.job_id);
          auto it = rows.entries.constFind(id);
          if (it == rows.entries.cend() || it->job.state != job.state || it->job.attempt != job.attempt)
            receive({am::jobs::EventKind::state_changed, job, {}});
        }
      });
    }
  }
  refreshRows();
}
void JobCenter::openCenter(QString id, bool questions) {
  if (!windowReady) return;
  if (!id.isEmpty() || questions) {
    search->clear();
    filters->button(questions ? 2 : 0)->setChecked(true);
    if (questions)
      for (const auto& key : rows.order)
        if (rows.entries[key].job.state == State::needs_decision) {
          id = key;
          break;
        }
  }
  fill(id);
  bringForward(this);
  tree->setFocus();
}
void JobCenter::receive(const am::jobs::JobEvent& e) {
  if (!windowReady) return;
  const QString id = text(e.job.job_id);
  lastEvent.insert(id, ++eventNumber);
  auto it = rows.entries.find(id);
  if (e.kind == am::jobs::EventKind::progress && it != rows.entries.end()) {
    it->job.progress = e.job.progress;
    it->rate = e.rate.value_or(0);
    // The executor reports the current file, which may change many times per asset.
    if (tree->selectedItems().size() == 1 && selected() == id && heading->text() != title(id)) heading->setText(title(id));
    updateProgress(id);
    emit activityChanged();
    return;
  }
  if (it == rows.entries.end()) rows.order.append(id);
  auto source = it == rows.entries.end() ? QString{} : it->source;
  auto row = describeJob(e.job, source);
  if (it != rows.entries.end() && e.job.type == "import.asset") row.title = it->title;
  retainName(row, it == rows.entries.end() ? nullptr : &*it);
  rows.entries.insert(id, std::move(row));
  if (e.kind == am::jobs::EventKind::finished && e.job.type == "metadata.bulk" && !window->finishing) {
    window->catalog->model->checkIndex();
    window->catalog->searchBar->refreshIndex();
  }
  if (!repaintJobs.isActive()) repaintJobs.start(0);
}
QString JobCenter::selected() const {
  const auto* currentItem = tree->currentItem();
  if (currentItem && currentItem->isSelected()) return currentItem->data(0, Qt::UserRole).toString();
  return selection().value(0);
}
QStringList JobCenter::family(const QString& id) const {
  if (groups.contains(id)) return groups.value(id);
  auto list = children.value(id);
  list.prepend(id);
  return list;
}
QStringList JobCenter::retryState(const QStringList& parts) const {
  QStringList state{window->libraryId};
  for (const auto& id : parts)
    if (auto it = rows.entries.constFind(id); it != rows.entries.cend())
      state << id + "/" + QString::number(int(it->job.state)) + (retried.contains(id) ? "/retried" : "");
  return state;
}
app::WindowBulk JobCenter::retryFor(const QStringList& parts) const {
  std::vector<const am::contracts::JobRecord*> records;
  for (const auto& id : parts) {
    auto it = rows.entries.constFind(id);
    if (it == rows.entries.cend() || !job_terminal(it->job.state)) return {};
    if (it->job.state == State::succeeded && !it->errors.empty() && !retried.contains(id))
      records.push_back(&it->job);
  }
  if (records.empty()) return {};
  auto plan = app::retry_bulk(records, window->libraryId.toStdString());
  return plan ? std::move(*plan) : app::WindowBulk{};
}
void JobCenter::refreshRows() {
  children.clear();
  groups.clear();
  retried.clear();
  for (const auto& id : rows.order) {
    auto& row = rows.entries[id];
    if (row.job.type == "metadata.bulk" && row.params["window_library"].toString() == window->libraryId) {
      const auto original = row.params["window_retry_of"].toString();
      if (!original.isEmpty()) retried.insert(original);
    }
    if (row.job.parent_id) children[text(*row.job.parent_id)].append(id);
    if (!row.group.isEmpty()) groups["@" + row.group].append(id);
  }
  updateClear();
  updateDock();
  window->bulk->refreshRetry();
  emit recordsChanged();
  emit activityChanged();
  if (isVisible())
    fill();
  else {
    items.clear();
    const QSignalBlocker guard(tree);
    tree->clear();
  }
}
QString JobCenter::title(const QString& id) const {
  if (groups.contains(id)) {
    QSet<QString> ids;
    QStringList fields;
    for (const auto& part : groups.value(id)) {
      const auto& row = rows.entries.constFind(part).value();
      fields << row.title;
      for (const auto& item : row.params["items"].toArray()) ids.insert(item.toObject()["asset_id"].toString());
      for (const auto& item : row.params["window_skipped"].toArray()) ids.insert(item.toString());
    }
    fields.removeDuplicates();
    if (fields.size() == 1) {
      const auto action = rows.entries.constFind(groups.value(id).first())->params["action"].toString();
      if (action == "trash") return tr("Move to Trash");
      if (action == "restore") return tr("Restore");
      if (action == "purge") return tr("Delete Permanently");
    }
    if (ids.size() == 1) return tr("Edit 1 asset · %1").arg(fields.join(", "));
    return tr("Edit %1 assets · %2").arg(ids.size()).arg(fields.join(", "));
  }
  const auto& row = rows.entries.constFind(id).value();
  auto n = children.value(id).size();
  if (row.job.type == "import.run" && n) return n == 1 ? tr("Import 1 asset") : tr("Import %1 assets").arg(n);
  if (row.job.type == "export.run") {
    if (!n) n = row.params["asset_ids"].toArray().size();
    if (n) return n == 1 ? tr("Export 1 asset") : tr("Export %1 assets").arg(n);
  }
  if (row.job.type == "metadata.bulk" && row.group.isEmpty()) {
    n = row.params["items"].toArray().size() + row.params["window_skipped"].toArray().size();
    if (row.params["action"] == "trash") return tr("Move to Trash");
    if (row.params["action"] == "restore") return tr("Restore");
    if (row.params["action"] == "purge") return tr("Delete Permanently");
    if (row.invalid || row.title.isEmpty()) return tr("Bulk edit");
    return n == 1 ? tr("Edit 1 asset · %1").arg(row.title) : tr("Edit %1 assets · %2").arg(n).arg(row.title);
  }
  if ((row.job.type == "import.asset" || row.job.type == "export.asset") && row.title != tr("Asset"))
    return (row.job.type == "import.asset" ? tr("Import “%1”") : tr("Export “%1”")).arg(row.title);
  return row.title;
}
int JobCenter::percent(const QString& id) const {
  const auto list = groups.contains(id) ? groups.value(id) : children.value(id);
  if (!list.isEmpty()) {
    const auto done = std::count_if(list.begin(), list.end(),
                                    [&](const auto& k) { return job_finished(rows.entries.constFind(k)->job.state); });
    return int(100 * done / list.size());
  }
  const auto& p = rows.entries.constFind(id)->job.progress;
  if (!p.done || !p.total || !*p.total) return -1;
  return int(std::round(std::min(1., double(*p.done) / double(*p.total)) * 100));
}

QString JobCenter::questionText(const QString& kind) {
  if (kind == "probe") return tr("Continue the test job?");
  if (kind == "am.import.run.asset_in_trash") return tr("This asset is in Trash and its source has changed.");
  return guiMessage(kind.toStdString());
}

void JobCenter::setProgress(QTreeWidgetItem* item, const QString& id) const {
  constexpr int name = 0;
  const auto& row = rows.entries.constFind(primary(id)).value();
  item->setToolTip(name, item->text(name));
  const bool active = row.job.state == State::running;
  auto value = stateText(id);
  if (item->treeWidget() == dockList && row.job.state == State::needs_decision) {
    const auto kind = row.decision["kind"].toString();
    const auto prompt = questionText(kind);
    if (!prompt.isEmpty() && prompt != kind) value = prompt;
  }
  item->setText(name + 1, value);
  item->setData(name + 1, Qt::UserRole, active ? percent(id) : -1);
  item->setToolTip(name + 1, active ? progressLabel(id, true) : value);
}

QString JobCenter::stateText(const QString& id) const {
  const auto& row = rows.entries.constFind(primary(id)).value();
  if (!row.backupResult.isEmpty()) return row.backupResult;
  if (row.job.state == State::running) return progressLabel(id);
  if (!job_finished(row.job.state) || row.job.state == State::cancelled) return label(row.job.state);
  if (row.job.type == "metadata.bulk") {
    QSet<QString> changed, same, failed;
    for (const auto& part : family(id)) {
      const auto& field = rows.entries.constFind(part).value();
      failed.unite(field.errors);
      const auto& result = field.result;
      const auto output = result.contains("checkpoint") ? result["checkpoint"].toObject() : result;
      for (auto value : output["rows"].toArray()) {
        const auto asset = value.toObject();
        const auto key = asset["asset_id"].toString();
        if (key.isEmpty()) continue;
        if (asset["outcome"] == "changed") changed.insert(key);
        else if (asset["outcome"] == "no_op") same.insert(key);
        else failed.insert(key);
      }
    }
    if (!failed.empty() || !same.empty()) {
      QStringList parts;
      same.subtract(changed).subtract(failed);
      const auto partial = changed & failed;
      changed.subtract(partial);
      failed.subtract(partial);
      if (!changed.empty()) parts << tr("%1 changed").arg(changed.size());
      if (!partial.empty()) parts << tr("%1 partially changed").arg(partial.size());
      if (!same.empty()) parts << tr("%1 needed no changes").arg(same.size());
      if (!failed.empty()) parts << tr("%1 not changed").arg(failed.size());
      if (row.job.state == State::failed) parts.prepend(label(row.job.state));
      return parts.join(", ");
    }
  }
  if (children.contains(id)) {
    int done = 0, failed = 0, skipped = 0;
    for (const auto& key : children.value(id)) {
      const auto& part = rows.entries.constFind(key).value();
      if (job_action_allowed(part.job.state, "retry")) ++failed;
      else if (part.job.state == State::succeeded) {
        if (part.result["status"] == "skipped") ++skipped;
        else ++done;
      }
    }
    if (failed) {
      auto text = tr("%1 done, %2 failed").arg(done).arg(failed);
      if (skipped) text += tr(", %1 skipped").arg(skipped);
      return text;
    }
  }
  if (row.job.state == State::succeeded && row.attention) return tr("Completed with issues");
  return label(row.job.state);
}

QString JobCenter::progressLabel(const QString& id, bool showRate) const {
  const auto list = groups.contains(id) ? groups.value(id) : children.value(id);
  if (!list.isEmpty()) {
    const auto done = std::count_if(list.begin(), list.end(),
                                    [&](const auto& k) { return job_finished(rows.entries.constFind(k)->job.state); });
    return tr("%1 of %2").arg(done).arg(list.size());
  }
  const auto& row = rows.entries.constFind(id).value();
  if (row.job.type == "library.rebuild" && row.job.state == State::cancelled &&
      row.result["message_id"] == "am.jobs.rebuild_superseded")
    return guiMessage("am.jobs.rebuild_superseded");
  if (!row.backupResult.isEmpty()) {
    if (row.job.state == State::failed) return row.warnings.value(0, tr("No backup published"));
    if (!row.result["assets"].isDouble()) return row.backupResult;
    const auto copied = row.result["assets"].toInteger();
    return copied == 1 ? tr("One asset copied") : tr("%1 assets copied").arg(copied);
  }
  const auto& p = row.job.progress;
  const bool bytes = p.unit == "bytes";
  const bool runningNow = row.job.state == State::running;
  if (runningNow) {
    if (p.stage == "verifying") return tr("Verifying");
    if (p.stage == "committing" || p.stage == "finishing") return tr("Finishing");
    if (p.stage == "writing" || (bytes && p.done && p.total && *p.done >= *p.total))
      return tr("Writing");
  }
  QString value = text(p.stage);
  if (p.done && p.total) {
    if (bytes) {
      value = dataSizeText(double(*p.total), *p.done);
      if (*p.total) value = tr("%1% · %2").arg(percent(id)).arg(value);
    } else value = tr("%1 of %2").arg(*p.done).arg(*p.total);
  } else if (value.isEmpty()) value = label(row.job.state);
  if (row.rate > 0 && std::isfinite(row.rate) && runningNow && p.done && p.total && *p.done < *p.total) {
    if (bytes) {
      // Import rates cover the entire attempt, including replayed prefixes.
      if (showRate) value += tr(" · %1/s").arg(dataSizeText(row.rate));
    } else if (showRate) {
      value += tr(" · %1 %2/s").arg(row.rate, 0, 'f', 2).arg(text(p.unit));
      const auto seconds = std::ceil(double(*p.total - *p.done) / row.rate);
      if (std::isfinite(seconds)) value += tr(" · ≈ %1 s left").arg(seconds, 0, 'f', 0);
    }
  }
  return value;
}
void JobCenter::fill(QString select) {
  const QSignalBlocker block(tree);
  const QSignalBlocker noScroll(tree->verticalScrollBar());
  const bool navigate = !select.isEmpty();
  const auto previous = navigate ? QStringList{} : selection();
  if (!navigate) select = selected();
  const int scroll = tree->verticalScrollBar()->value();
  const int horizontal = tree->horizontalScrollBar()->value();
  const int loaded = tree->topLevelItemCount();
  QSet<QString> expanded;
  for (auto it = items.cbegin(); it != items.cend(); ++it)
    if (it.value()->isExpanded()) expanded.insert(it.key());
  const auto needle = search->text().trimmed();
  const auto filter = filters->checkedId();
  const auto before = cutoff()();
  older->setVisible(filter == 4 && !before.empty());
  visible.clear();
  int counts[5]{};
  QSet<QString> seen;
  for (const auto& key : rows.order) {
    const auto& r = rows.entries.constFind(key).value();
    if (r.job.parent_id) continue;
    auto id = r.group.isEmpty() ? key : "@" + r.group;
    if (!r.group.isEmpty()) {
      if (seen.contains(id)) continue;
      seen.insert(id);
    }
    bool active = !job_finished(r.job.state), ask = r.job.state == State::needs_decision;
    bool attention = r.attention && !retried.contains(key);
    bool found = needle.isEmpty() || r.title.contains(needle, Qt::CaseInsensitive) ||
                 r.source.contains(needle, Qt::CaseInsensitive);
    if (!found && (id != key || r.job.type == "import.run" || r.job.type == "export.run" || r.job.type == "metadata.bulk"))
      found = title(id).contains(needle, Qt::CaseInsensitive);
    const auto& parts = r.group.isEmpty() ? children : groups;
    auto list = parts.constFind(id);
    if (list != parts.cend()) for (const auto& part : *list) {
      const auto& row = rows.entries.constFind(part).value();
      active |= !job_finished(row.job.state);
      ask |= row.job.state == State::needs_decision;
      attention |= row.attention && !retried.contains(text(row.job.job_id));
      if (!found) found = row.title.contains(needle, Qt::CaseInsensitive) || row.source.contains(needle, Qt::CaseInsensitive);
    }
    if (!found) continue;
    const bool old = !older->isChecked() && !attention && r.job.type == "import.run" && r.job.finished_at &&
                     *r.job.finished_at < before;
    const bool matches[] = {true, active, ask, attention, !active && !old};
    for (int i = 0; i < 5; ++i) counts[i] += matches[i];
    if (matches[filter]) visible << id;
  }
  for (int i = 0; i < 5; ++i)
    filters->button(i)->setText(filterLabels[i] + " " + QString::number(counts[i]));
  showScan();
  if (filter == 4)
    std::reverse(visible.begin(), visible.end());
  else
    std::stable_partition(visible.begin(), visible.end(),
                          [this](const auto& id) { return !job_finished(rows.entries.constFind(primary(id))->job.state); });
  count->setText(visible.size() == 1 ? tr("1 job shown") : tr("%1 jobs shown").arg(visible.size()));
  tree->setUpdatesEnabled(false);
  items.clear();
  tree->clear();
  more(std::max(pageSize, loaded));
  if (previous.size() > 1) {
    for (const auto& id : previous) {
      const auto parent = rows.entries.value(id).job.parent_id;
      const auto index = visible.indexOf(parent ? text(*parent) : id);
      if (index >= tree->topLevelItemCount()) more(static_cast<int>(index + 1));
    }
  }
  const auto parent = rows.entries.value(select).job.parent_id;
  const bool keepSelection = visible.contains(parent ? text(*parent) : select);
  if (!navigate && !keepSelection && !items.contains(select)) select.clear();
  while ((navigate || keepSelection) && !items.contains(select) && tree->topLevelItemCount() < visible.size())
    more(tree->topLevelItemCount() + pageSize);
  for (const auto& id : expanded)
    if (items.contains(id)) items[id]->setExpanded(true);
  auto* target = items.value(select, tree->topLevelItem(0));
  if (target) {
    if (target->parent() && navigate) target->parent()->setExpanded(true);
    tree->setCurrentItem(target);
    if (!previous.isEmpty()) {
      tree->clearSelection();
      for (const auto& id : previous)
        if (auto* retained = items.value(id)) retained->setSelected(true);
      if (tree->selectedItems().isEmpty()) target->setSelected(true);
      else if (!target->isSelected())
        tree->setCurrentItem(tree->selectedItems().first(), 0, QItemSelectionModel::NoUpdate);
    }
    if (navigate) tree->scrollToItem(target);
  }
  tree->setUpdatesEnabled(true);
  if (!navigate) {
    tree->verticalScrollBar()->setValue(scroll);
    tree->horizontalScrollBar()->setValue(horizontal);
  }
  describe();
}
QString JobCenter::primary(const QString& id) const {
  if (!groups.contains(id)) return id;
  const auto list = groups.value(id);
  for (const auto& part : list)
    if (!job_finished(rows.entries.constFind(part)->job.state)) return part;
  for (const auto& part : list)
    if (rows.entries.constFind(part)->attention) return part;
  return list.first();
}
void JobCenter::more(int limit) {
  auto add = [&](const QString& key, QTreeWidgetItem* parent) {
    const auto& row = rows.entries[primary(key)];
    const auto& job = row.job;
    auto* item = parent ? new QTreeWidgetItem(parent) : new QTreeWidgetItem(tree);
    items.insert(key, item);
    item->setData(0, Qt::UserRole, key);
    item->setIcon(1, symbol(iconState(row)));
    item->setText(0, title(key));
    setProgress(item, key);
    item->setText(2, when(job.started_at));
    auto stamp = when(job.started_at, true);
    if (job_finished(job.state) && job.finished_at) stamp += tr("\nEnded %1").arg(when(job.finished_at, true));
    item->setToolTip(2, stamp);
    return item;
  };
  for (int i = tree->topLevelItemCount(); i < limit && i < visible.size(); ++i) {
    const auto& id = visible.at(i);
    auto* item = add(id, nullptr);
    for (const auto& k : groups.contains(id) ? groups.value(id) : children.value(id)) add(k, item);
    if (filters->checkedId() == 2) item->setExpanded(true);
  }
}
void JobCenter::updateProgress(const QString& id) {
  if (auto* item = dockItems.value(id)) {
    item->setText(0, title(id));
    setProgress(item, id);
  }
  if (current == id) {
    auto value = title(id) + " · " + progressLabel(id);
    running->setText(running->fontMetrics().elidedText(value, Qt::ElideRight, 230));
    running->setToolTip(value);
  }
  if (auto* item = items.value(id)) {
    item->setText(0, title(id));
    setProgress(item, id);
  }
  if (tree->selectedItems().size() > 1 || !rows.entries.contains(id) || selected().isEmpty() || primary(selected()) != id) return;
  const auto& row = rows.entries[id];
  const auto& p = row.job.progress;
  const auto value = progressLabel(selected(), true);
  if (value != progressText->text()) {
    const int start = progressText->selectionStart();
    const int length = int(progressText->selectedText().size());
    progressText->setText(value);
    if (start >= 0 && start < value.size()) progressText->setSelection(start, std::min(length, int(value.size()) - start));
  }
  progressText->setVisible(progressText->text() != label(row.job.state) && (row.backupResult.isEmpty() || row.job.state != State::failed));
  progress->setVisible(row.backupResult.isEmpty() && (row.job.state == State::running || (p.total && p.done)));
  if (p.done && p.total && *p.total) {
    progress->setRange(0, 100);
    progress->setValue(int(100.0 * double(*p.done) / double(*p.total)));
  } else
    progress->setRange(0, 0);
}

QString JobCenter::neighbour(const QString& id, int direction) const {
  QStringList queue;
  for (const auto& candidate : rows.order) {
    const auto& j = rows.entries.constFind(candidate)->job;
    if (!j.parent_id && j.priority == rows.entries.constFind(id)->job.priority && job_action_allowed(j.state, "move"))
      queue.append(candidate);
  }
  auto i = queue.indexOf(id);
  if (i < 0 || i + direction < 0 || i + direction >= queue.size()) return {};
  return direction < 0 ? queue[i - 1] : queue.value(i + 2, "last");
}
void JobCenter::describe() {
  QString focusedId, focusedAction, selectedPart;
  if (actions) {
    if (auto* focus = focusWidget(); focus && actions->isAncestorOf(focus)) {
      focusedId = actions->property("jobId").toString();
      focusedAction = focus->objectName();
    }
    if (auto* parts = actions->findChild<QListWidget*>("jobParts"); parts && parts->currentItem())
      selectedPart = parts->currentItem()->data(Qt::UserRole).toString();
    details->removeWidget(actions);
    actions->hide();
    for (auto* a : actions->findChildren<QAction*>()) a->setObjectName({});
    for (auto* w : actions->findChildren<QWidget*>()) w->setObjectName({});
    actions->deleteLater();
  }
  actions = new QWidget;
  actions->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
  auto* layout = new QVBoxLayout(actions);
  layout->setContentsMargins(0, 0, 0, 0);
  details->addWidget(actions);
  const auto key = selected();
  if (key.isEmpty() || !rows.entries.contains(primary(key))) {
    heading->setText(tr("Select a job"));
    progressText->hide();
    progress->hide();
    progressText->clear();
    return;
  }
  const auto id = primary(key);
  actions->setProperty("jobId", id);
  const auto& row = rows.entries[id];
  const auto& j = row.job;
  heading->setText(title(key));
  updateProgress(id);
  auto* menu = new QMenu(actions);
  menu->setToolTipsVisible(true);
  auto* footer = new ButtonRows;
  auto* frame = new QFrame;
  frame->setFrameShape(QFrame::StyledPanel);
  // Spare height goes below the actions, not between the lines.
  frame->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Maximum);
  auto* info = new QVBoxLayout(frame);
  rules::applySpacing(info, rules::gap);
  auto* fixes = new ButtonRows;
  const bool question = j.state == State::needs_decision;
  const bool trouble = row.attention || !row.errors.empty() ||
      std::ranges::any_of(groups.value(key), [this](const auto& part) { return rows.entries[part].attention; });
  const auto keys = selection();
  const bool single = keys.size() == 1;
  const bool framed = single && (question || trouble);
  layout->addWidget(frame);
  frame->setVisible(framed);
  auto* body = framed ? info : layout;
  auto* head = body;  // The first line stands beside the icon.
  if (framed && row.backupResult.isEmpty()) {
    auto* top = new QHBoxLayout;
    auto* icon = icons::label(symbol(iconState(row)));
    top->addWidget(icon, 0, Qt::AlignTop);
    head = new QVBoxLayout;
    top->addLayout(head, 1);
    info->addLayout(top);
  }
  if (single && !question && row.backupResult.isEmpty() && j.state != State::running)
    line(head, j.state == State::queued ? tr("Waiting for its turn.") : stateText(key), trouble);
  const auto reason = pending ? tr("A job command is in progress.") : blocked;
  auto addOption = [&](QString name, QString caption, auto handler, bool mutate = true) {
    auto* entry = menu->addAction(caption);
    entry->setObjectName("job" + name);
    entry->setEnabled(!mutate || (writable() && !pending));
    if (!entry->isEnabled()) entry->setToolTip(reason);
    connect(entry, &QAction::triggered, this, handler);
  };
  auto finishActions = [&] {
    info->addWidget(fixes);
    fixes->setVisible(!fixes->empty());
    if (!menu->isEmpty()) {
      auto* moreButton = new QToolButton;
      moreButton->setText(tr("More"));
      moreButton->setObjectName("jobMore");
      moreButton->setMenu(menu);
      moreButton->setPopupMode(QToolButton::InstantPopup);
      footer->addWidget(moreButton);
    }
    layout->addWidget(footer);
    footer->setVisible(!footer->empty());
    layout->addStretch(1);
  };
  auto button = [&](QString name, QString caption, auto handler, bool mutate = true) {
    auto* b = new QPushButton(caption);
    b->setAutoDefault(false);
    b->setObjectName("job" + name);
    b->setAccessibleName(caption);
    b->setEnabled(!mutate || (writable() && !pending));
    connect(b, &QPushButton::clicked, this, handler);
    if (!b->isEnabled()) b->setToolTip(reason);
    const bool fix = name.startsWith("Answer_") || name == "select" || name.startsWith("retry");
    (framed && fix ? fixes : footer)->addWidget(b);
    return b;
  };
  if (keys.size() > 1 || groups.contains(key)) {
    heading->setText(keys.size() > 1 ? tr("%1 selected").arg(keys.size()) : title(key));
    progressText->hide();
    progress->hide();
    for (const auto& verb : {QStringLiteral("retry"), QStringLiteral("pause"), QStringLiteral("resume"),
                             QStringLiteral("cancel"), QStringLiteral("remove")}) {
      const auto ids = targets(keys, verb);
      if (ids.isEmpty()) continue;
      const auto* command = window->registry().find("jobs." + verb.toStdString());
      if (!command) continue;
      const auto caption = QCoreApplication::translate("WindowCommands", command->title.c_str());
      auto run = [this, ids, verb] { batch(ids, verb); };
      if (verb == "remove") addOption(verb, tr("Remove from History %1…").arg(ids.size()), run);
      else button(verb, tr("%1 %2").arg(single && verb == "retry" ? tr("Retry Failed") : caption).arg(ids.size()), run);
    }
    if (keys.size() > 1) {
      finishActions();
      actions->show();
      return;
    }
  }
  auto allowed = [&](std::string_view verb) { return job_action_allowed(j.state, verb); };
  if (allowed("answer")) {
    const auto kind = row.decision["kind"].toString();
    const auto prompt = questionText(kind);
    line(head, prompt, true)->setObjectName("jobQuestion");
    if (prompt == kind) {
      auto* dataView = new QPlainTextEdit(text(j.decision_json.value_or("{}")));
      dataView->setReadOnly(true);
      dataView->setAccessibleName(tr("Question data"));
      dataView->setMaximumHeight(120);
      body->addWidget(dataView);
    } else if (kind == "am.import.run.asset_in_trash")
      line(body, tr("Skip leaves it in Trash. To import it again, restore it or delete it permanently first, then choose Retry."));
    else if (kind == "am.import.run.ready_conflict")
      line(body, tr("Skip leaves the existing asset unchanged."));
    else if (kind == "am.import.run.child_decision")
      line(body, tr("Retry checks the import again after you resolve the asset questions."));
    for (const auto& opt : row.decision["options"].toArray()) {
      if (!opt.isString()) continue;
      const auto choice = opt.toString();
      const auto caption = answerLabel(kind, choice);
      auto* b = button("Answer_" + choice, caption, [this, id, choice] {
        dispatch([id, choice](auto& owner) { return owner.answer(id.toStdString(), choice.toStdString()); });
      });
      auto literal = caption;
      b->setText(literal.replace("&", "&&"));
      b->setAccessibleName(tr("Answer: %1").arg(caption));
    }
    line(layout, tr("Your answer applies only to this job."));
  } else if (row.decision["kind"].toString() == "am.import.run.child_decision") {
    // Older histories can retain a question after a transition. Show it
    // as recorded, without offering a second answer.
    line(body, guiMessage("am.import.run.child_decision"), true)->setObjectName("jobPastQuestion");
    QStringList choices;
    for (const auto& option : row.decision["options"].toArray())
      if (option.isString()) choices.append(answerLabel(row.decision["kind"].toString(), option.toString()));
    line(body, choices.join(", "))->setObjectName("jobPastOptions");
  }
  if (!row.backupResult.isEmpty()) {
    auto* outcome = new QHBoxLayout;
    auto* marker = icons::label(symbol(iconState(row)), style()->pixelMetric(QStyle::PM_LargeIconSize));
    outcome->addWidget(marker);
    auto* description = new QLabel(row.backupResult);
    description->setObjectName("backupOutcome");
    description->setWordWrap(true);
    auto font = description->font();
    font.setBold(true);
    description->setFont(font);
    outcome->addWidget(description, 1);
    body->addLayout(outcome);
    if (j.state == State::failed) line(body, tr("No backup was published."));
    else {
      const auto missing = row.result["failed"].toArray();
      const auto damaged = row.result["known_source_damage"].toArray();
      if (!damaged.isEmpty()) line(body, tr("The original assets were already damaged. Their bytes were copied."));
      if (!missing.isEmpty() || !damaged.isEmpty()) {
        auto* list = new QListWidget;
        list->setObjectName("backupLosses");
        list->setAccessibleName(tr("Missing or damaged assets"));
        for (const auto& value : missing) {
          const auto item = value.toObject();
          const auto asset = item["asset_id"].toString();
          auto* entry = new QListWidgetItem(tr("Missing · %1 · %2").arg(rows.assets.display(asset), item["code"].toString()), list);
          entry->setToolTip(asset);
        }
        for (const auto& value : damaged) {
          const auto asset = value.toString();
          auto* entry = new QListWidgetItem(tr("Source damage · %1").arg(rows.assets.display(asset)), list);
          entry->setToolTip(asset);
        }
        list->setMinimumHeight(list->fontMetrics().height() * 3);
        list->setMaximumHeight(list->fontMetrics().height() * 8);
        list->setWordWrap(true);
        list->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
        list->setTextElideMode(Qt::ElideNone);
        body->addWidget(list);
      }
    }
    const auto path = row.result["path"].toString(row.source);
    const QFileInfo destination(path);
    auto* location = line(body, QDir::toNativeSeparators(destination.fileName().startsWith("am-backup-") ? destination.path() : path));
    location->setToolTip(QDir::toNativeSeparators(path));
  } else if (!row.source.isEmpty() && row.source != row.title && row.source != row.params["plan_path"].toString())
    line(body, row.source);
  for (const auto& problem : window->fileActions->warnings(row)) line(body, problem);
  if (row.backupResult.isEmpty() && row.attention && row.warnings.empty() && job_finished(j.state) && row.errors.empty()) line(body, tr("Some assets need attention."));
  if (j.type == "library.verify" && j.state == State::succeeded && row.result.contains("checked"))
    line(body, tr("%1 checked · %2 corrupt · %3 unreadable · %4 unsupported")
                     .arg(row.result["checked"].toInteger())
                     .arg(row.result["corrupt"].toInteger())
                     .arg(row.result["unreadable"].toInteger())
                     .arg(row.result["unsupported"].toInteger()));
  if (j.type == "metadata.bulk" && trouble) {
    QStringList errors;
    for (const auto& k : family(key)) {
      const auto& part = rows.entries.constFind(k).value();
      if (retried.contains(k))
        line(body, (groups.contains(key) ? part.title + " · " : QString{}) + tr("Retried in a later job."));
      for (const auto& value : part.params["window_skipped"].toArray())
        errors << rows.assets.display(value.toString()) + " · " + part.title + " · " +
                  guiMessage("am.metadata.unwritten_changes");
      if (k != id) for (const auto& warning : part.warnings) line(body, part.title + " · " + warning);
      const auto result = part.result.contains("checkpoint") ? part.result["checkpoint"].toObject() : part.result;
      for (auto value : result["rows"].toArray()) {
        const auto entry = value.toObject();
        const auto asset = entry["asset_id"].toString();
        if (!part.errors.contains(asset) || entry["outcome"] == "changed" || entry["outcome"] == "no_op") continue;
        const auto problem = entry["error"].toObject()["message_id"].toString(entry["message_id"].toString());
        auto message = rows.assets.display(asset) + " · " + part.title;
        if (!problem.isEmpty()) message += " · " + guiMessage(problem.toStdString());
        errors << message;
      }
    }
    if (!errors.empty()) {
      auto* list = new QListWidget;
      list->setAccessibleName(tr("Assets with problems"));
      list->setWordWrap(true);
      list->setMaximumHeight(155);
      list->addItems(errors);
      body->addWidget(list);
    }
  }
  if (j.state == State::running) line(layout, tr("Started  %1").arg(when(j.started_at)))->setToolTip(when(j.started_at, true));
  else if (job_finished(j.state))
    line(layout, tr("Started  %1\nEnded    %2").arg(when(j.started_at), when(j.finished_at)))
        ->setToolTip(when(j.started_at, true) + "\n" + when(j.finished_at, true));
  else if (j.started_at && j.state != State::queued)
    line(layout, tr("Started  %1").arg(when(j.started_at)))->setToolTip(when(j.started_at, true));
  const auto parts = groups.contains(key) ? groups.value(key) : children.value(id);
  QStringList failed;
  bool settled = true;
  for (const auto& part : parts) {
    auto state = rows.entries[part].job.state;
    if (!job_finished(state)) settled = false;
    if (job_action_allowed(state, "retry")) failed << part;
  }
  auto perform = [&](const QString& verb, QString caption) {
    auto* b = button(verb, caption, [this, id, verb] { control(id, verb); });
    if (verb == "retry" && (j.type == "asset.files" || j.type == am::model_axis::job_type) && targets({id}, verb).isEmpty()) {
      b->setEnabled(false);
      b->setToolTip(FileActions::tr("A file change is already in progress."));
    }
  };
  if (!groups.contains(key) && allowed("pause")) perform("pause", tr("Pause"));
  if (!groups.contains(key) && allowed("resume")) perform("resume", j.state == State::paused ? tr("Resume") : tr("Try Now"));
  if (!groups.contains(key) && allowed("retry") && (!j.parent_id || (rows.entries.contains(text(*j.parent_id)) &&
                                            !job_terminal(rows.entries[text(*j.parent_id)].job.state))))
    perform("retry", failed.isEmpty() || groups.contains(key) ? tr("Retry") : tr("Retry Failed"));
  if (!failed.isEmpty() && !groups.contains(key) && !job_finished(j.state) && !allowed("retry")) {
    auto ids = targets({key}, "retry");
    if (!ids.empty()) button("retryFailed", tr("Retry Failed"), [this, ids] { batch(ids, "retry"); });
  }
  if (!groups.contains(key) && allowed("cancel")) perform("cancel", tr("Cancel"));
  if (!groups.contains(key) && allowed("move") && !j.parent_id) {
    if (!neighbour(id, -1).isEmpty()) addOption("up", tr("Move Up"), [this, id] { control(id, "up"); });
    if (!neighbour(id, 1).isEmpty()) addOption("down", tr("Move Down"), [this, id] { control(id, "down"); });
  }
  if (allowed("result") && !(j.type == "library.backup" && j.state == State::failed)) button("result", tr("Show Result"), [this, key] { result(key, false); }, false);
  if (j.type == "metadata.bulk" && trouble) {
    const auto sources = family(key);
    auto request = retryFor(sources);
    if (!request.retry_of.empty()) {
      auto* b = button("retryBulk", tr("Retry Failed"), [this, sources] { window->bulk->retry(sources, true); });
      auto refresh = [this, b, request = std::move(request)] {
        const auto why = pending ? tr("A job command is in progress.") : window->bulk->retryReason(request);
        b->setEnabled(why.isEmpty());
        b->setToolTip(why);
      };
      connect(window->bulk, &BulkController::activityChanged, b, refresh);
      connect(window->bulk, &BulkController::finished, b, refresh);
      connect(window->drafts, &DraftQueue::progress, b, refresh);
      connect(this, &JobCenter::activityChanged, b, refresh);
      refresh();
    }
  }
  if (!row.errors.empty() || !failed.empty() || std::ranges::any_of(parts, [this](const auto& k) { return !rows.entries[k].errors.empty(); }))
    button("select", tr("Select in Catalog"), [this, key] { result(key, true); }, false);
  addOption("technical", tr("Technical Details…"), [this, id] { technical(id); }, false);
  if (allowed("remove") && settled && !j.parent_id && !groups.contains(key))
    addOption("remove", tr("Remove from History…"), [this, id] { control(id, "remove"); });
  finishActions();
  if (!parts.isEmpty()) {
    line(layout, tr("Parts and assets (%1)").arg(parts.size()), true);
    auto* list = new QListWidget;
    list->setObjectName("jobParts");
    list->setAccessibleName(tr("Parts and assets"));
    list->setMaximumHeight(155);
    for (const auto& part : parts) {
      const auto state = rows.entries[part].job.state;
      auto* item = new QListWidgetItem(symbol(state), title(part) + " · " + label(state), list);
      item->setData(Qt::UserRole, part);
      if (part == selectedPart) list->setCurrentItem(item);
    }
    auto pick = [this](QListWidgetItem* item) {
      if (auto* target = items.value(item->data(Qt::UserRole).toString())) {
        target->parent()->setExpanded(true);
        tree->setCurrentItem(target, 0, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
      }
    };
    connect(list, &QListWidget::itemActivated, this, pick);
    connect(list, &QListWidget::itemClicked, this, pick);
    layout->addWidget(list);
  }
  actions->show();
  if (focusedId == id && !focusedAction.isEmpty())
    if (auto* focus = actions->findChild<QWidget*>(focusedAction); focus && focus->isEnabled()) focus->setFocus();
}
QStringList JobCenter::selection() const {
  QStringList keys;
  for (auto* item : tree->selectedItems()) keys << item->data(0, Qt::UserRole).toString();
  return keys;
}

QStringList JobCenter::targets(const QStringList& keys, const QString& verb) const {
  QStringList result;
  const auto command = verb.toStdString();
  QSet<QString> seen;
  QSet<QString> retrying;
  auto eligible = [&](const QString& id) {
    auto it = rows.entries.constFind(id);
    if (it == rows.entries.cend() || !job_action_allowed(it->job.state, command)) return false;
    if (verb == "retry" && (it->job.type == "asset.files" || it->job.type == am::model_axis::job_type)) {
      const auto asset = it->params["asset_id"].toString();
      if (retrying.contains(asset) || window->fileActions->busy(asset, id)) return false;
    }
    if (verb == "remove") {
      if (it->job.parent_id) return false;
      for (const auto& part : children.value(id))
        if (!job_finished(rows.entries.constFind(part)->job.state)) return false;
    }
    if (it->job.parent_id && verb == "retry") {
      const auto parent = rows.entries.constFind(text(*it->job.parent_id));
      if (parent == rows.entries.cend() || job_terminal(parent->job.state)) return false;
    }
    return true;
  };
  auto append = [&](const QString& id) {
    if (!seen.contains(id) && eligible(id)) {
      result << id;
      seen.insert(id);
      if (verb == "retry" && (rows.entries.value(id).job.type == "asset.files" ||
                              rows.entries.value(id).job.type == am::model_axis::job_type))
        retrying.insert(rows.entries.value(id).params["asset_id"].toString());
    }
  };
  for (const auto& key : keys) {
    if (groups.contains(key)) {
      for (const auto& id : groups.value(key)) append(id);
    } else if (eligible(key)) {
      append(key);
    } else if (verb == "retry" || verb == "resume") {
      for (const auto& part : children.value(key)) append(part);
    }
  }
  // The executor cascades root commands. A separate child command would
  // repeat the transition and report a spurious failure.
  result.removeIf([&](const QString& id) {
    const auto& parent = rows.entries.constFind(id)->job.parent_id;
    return parent && seen.contains(text(*parent));
  });
  return result;
}

bool JobCenter::canApply(const QString& verb) const {
  return writable() && !pending && (isVisible() || !contextSelection.isEmpty()) &&
         !targets(contextSelection.isEmpty() ? selection() : contextSelection, verb).isEmpty();
}

void JobCenter::applySelection(const QString& verb) {
  if (canApply(verb)) batch(targets(contextSelection.isEmpty() ? selection() : contextSelection, verb), verb);
}

void JobCenter::contextActions(QTreeWidget* list, QPoint point) {
  auto* item = list->itemAt(point);
  if (!item) item = list->currentItem();
  if (!item) return;
  if (!item->isSelected()) list->setCurrentItem(item);
  contextSelection = list == tree ? selection() : QStringList{item->data(0, Qt::UserRole).toString()};
  const MenuPlace place{am::contracts::CommandContext::library,
                        {"jobs.retry", "jobs.pause", "jobs.resume", "jobs.cancel", "jobs.remove"}};
  std::unique_ptr<QMenu> menu(window->contextMenu(list, place));
  if (menu) {
    for (auto* action : menu->actions()) {
      if (action->isSeparator()) continue;
      const auto ids = targets(contextSelection, action->objectName().section('.', 1));
      action->setVisible(!ids.isEmpty());
      if (contextSelection.size() > 1) action->setText(tr("%1 %2").arg(action->text()).arg(ids.size()));
    }
    if (!menu->isEmpty()) menu->exec(list->viewport()->mapToGlobal(point));
  }
  contextSelection.clear();
}

void JobCenter::batch(QStringList ids, QString verb) {
  if (ids.isEmpty() || !writable() || pending) return;
  if (ids.size() == 1 && selection().size() <= 1) {
    control(ids.first(), verb);
    return;
  }
  QStringList warnings;
  if (verb == "cancel") warnings << tr("Completed work will stay in place.");
  if (verb == "remove") warnings << tr("Saved files will stay in place.");
  for (const auto& id : ids) {
    const auto& row = rows.entries[id];
    if (verb == "remove" && row.job.type == "import.run")
      warnings << tr("Running the same import plan again can create duplicate assets.");
    if ((verb == "resume" || verb == "retry") && row.params["action"] == "purge")
      warnings << tr("Permanent deletion of the remaining assets will continue. This cannot be undone.");
    if (verb == "pause" && row.job.type == "library.backup")
      warnings << tr("Backup copying will restart from a new snapshot.");
  }
  warnings.removeDuplicates();
  if (!warnings.isEmpty()) {
    const int n = int(ids.size());
    const bool allRunning = std::ranges::all_of(ids, [&](const auto& id) { return rows.entries[id].job.state == State::running; });
    QString caption, prompt, action, cancel;
    if (verb == "cancel") {
      caption = action = tr("Cancel Jobs");
      prompt = tr("Cancel %Ln jobs?", nullptr, n);
      cancel = allRunning ? tr("Keep Running") : tr("Keep Jobs");
    } else if (verb == "remove") {
      caption = tr("Remove from History");
      action = tr("Remove");
      prompt = tr("Remove %Ln jobs from history?", nullptr, n);
    } else if (verb == "pause") {
      caption = tr("Pause Jobs");
      action = tr("Pause");
      prompt = tr("Pause %Ln jobs?", nullptr, n);
    } else {
      caption = verb == "resume" ? tr("Resume Jobs") : tr("Retry Jobs");
      action = verb == "resume" ? tr("Resume") : tr("Retry");
      prompt = verb == "resume" ? tr("Resume %Ln jobs?", nullptr, n) : tr("Retry %Ln jobs?", nullptr, n);
    }
    rules::Question box(this, "jobWarning", caption, prompt, warnings, action, cancel);
    if (!box.exec()) return;
  }
  struct Summary { int applied = 0; QMap<QString, int> failures; };
  auto summary = std::make_shared<Summary>();
  batchNotice->hide();
  dispatch([ids, verb, summary](auto& owner) -> am::Result<void> {
    for (const auto& id : ids) {
      auto done = verb == "remove" ? owner.remove(id.toStdString())
                                   : owner.control(verb.toStdString(), id.toStdString());
      if (done) ++summary->applied;
      else ++summary->failures[text(done.error().message_id)];
    }
    return {};
  }, [this, summary, total = ids.size()] {
    QStringList lines{tr("%1 completed · %2 failed").arg(summary->applied).arg(total - summary->applied)};
    for (auto it = summary->failures.cbegin(); it != summary->failures.cend(); ++it)
      lines << tr("%1 × %2").arg(it.value()).arg(guiMessage(it.key().toStdString()));
    batchNotice->setText(lines.join('\n'));
    batchNotice->show();
  });
}

void JobCenter::control(QString id, QString verb) {
  if (!writable() || pending || !rows.entries.contains(id)) return;
  const auto row = rows.entries.value(id);
  auto type = row.job.type;
  if (verb == "retry" && (type == "asset.files" || type == am::model_axis::job_type) && targets({id}, verb).isEmpty()) return;
  QString caption, prompt, action, cancel;
  QStringList notes;
  if ((verb == "resume" || verb == "retry") && row.params["action"].toString() == "purge") {
    caption = verb == "resume" ? tr("Resume Job") : tr("Retry Job");
    action = verb == "resume" ? tr("Resume") : tr("Retry");
    prompt = verb == "resume" ? tr("Resume “%1”?") : tr("Retry “%1”?");
    notes << tr("Permanent deletion of the remaining assets will continue. This cannot be undone.");
  } else if (verb == "remove") {
    caption = tr("Remove from History");
    prompt = children.value(id).isEmpty() ? tr("Remove “%1” from history?") :
                                           tr("Remove “%1” and its child jobs from history?");
    action = tr("Remove");
    notes << tr("Saved files will stay in place.");
    if (type == "import.run") notes << tr("Running the same import plan again can create duplicate assets.");
  } else if (verb == "pause" && type == "library.backup") {
    caption = tr("Pause Backup");
    action = tr("Pause");
    prompt = tr("Pause backup “%1”?");
    notes << tr("Backup copying will restart from a new snapshot.");
  } else if (verb == "cancel") {
    caption = action = tr("Cancel Job");
    prompt = tr("Cancel the remaining work for “%1”?");
    cancel = row.job.state == State::running ? tr("Keep Running") : tr("Keep Job");
    auto saved = row.assets;
    for (const auto& child : children.value(id)) saved.unite(rows.entries[child].assets);
    if (type == "import.run")
      notes << tr("%Ln imported assets stay in the library.", nullptr, int(saved.size()));
    else if (type == "metadata.bulk")
      notes << tr("Changes already written to assets will stay in place.");
    else
      notes << tr("Completed work will stay in place.");
  }
  if (!prompt.isEmpty()) {
    rules::Question box(this, "jobCancel", caption, prompt.arg(title(id)), notes, action, cancel);
    if (!box.exec()) return;
  }
  // The confirmation may have run a nested event loop through another poll.
  if (!writable()) window->warn(blocked);
  // The queue may have moved the job meanwhile. The answer still holds
  // while the new state accepts the same command.
  const auto command = verb == "up" || verb == "down" ? "move" : verb.toStdString();
  if (!writable() || !rows.entries.contains(id) || !job_action_allowed(rows.entries[id].job.state, command))
    return;
  if (verb == "up" || verb == "down") {
    auto before = neighbour(id, verb == "up" ? -1 : 1);
    if (before.isEmpty()) return;
    dispatch([id, before](auto& owner) {
      const auto to = before.toStdString();
      return owner.move(id.toStdString(), before == "last" ? std::nullopt : std::optional<std::string_view>(to));
    });
  } else
    dispatch([id, verb](auto& owner) {
      return verb == "remove" ? owner.remove(id.toStdString()) : owner.control(verb.toStdString(), id.toStdString());
    });
}
void JobCenter::dispatch(Work action, std::function<void()> completed) {
  if (!writable() || pending || window->finishing) return;
  pending = true;
  updateDock();
  updateClear();
  describe();
  commands.start([this, owner = window->owner, action = std::move(action), completed = std::move(completed)] {
    auto done = action(*owner);
    QMetaObject::invokeMethod(this, [this, source = std::weak_ptr(owner), done = std::move(done), completed] {
      if (!window->owner || window->owner != source.lock() || !windowReady) return;
      pending = false;
      updateDock();
      updateClear();
      if (!done) window->warn(guiMessage(done.error()), done.error().message_id);
      if (!window->finishing) window->readLibrary(true);
      describe();
      if (done && completed && !window->finishing) completed();
    });
  });
}
void JobCenter::result(const QString& key, bool errors) {
  if (!rows.entries.contains(primary(key))) return;
  const auto& row = rows.entries[primary(key)];
  const auto& type = row.job.type;
  if (type == "library.verify") {
    window->catalog->searchBar->showDamaged();
    hide();
    return;
  }
  if (!errors && (type == "library.backup" || type.starts_with("export."))) {
    auto path = type == "library.backup" ? row.result["path"].toString(row.params["to"].toString())
                                         : row.params["target_dir"].toString();
    if (!QDir::isAbsolutePath(path) || !QDir(path).exists() || !QDesktopServices::openUrl(QUrl::fromLocalFile(path))) {
      const auto message = tr("The result folder is unavailable.");
      window->recordMessage(message, am::log::Level::warning);
      rules::Question box(this, "folderMissing", tr("Job Center"), message, {}, {}, tr("Close"));
      box.exec();
    }
    return;
  }
  QSet<QString> ids;
  for (const auto& part : family(key)) ids.unite(errors ? rows.entries[part].errors : rows.entries[part].assets);
  if (ids.empty()) {
    if (errors) {
      rules::Question box(this, "noMatches", tr("Job Center"), tr("No matching assets are available in the catalog."), {}, {}, tr("Close"));
      box.exec();
    } else
      technical(primary(key));
    return;
  }
  const auto action = row.params["action"].toString();
  window->catalog->selectIds(ids, errors ? (action == "restore" || action == "purge") : action == "trash");
  hide();
}
void JobCenter::technical(const QString& id) {
  const auto& j = rows.entries[id].job;
  auto* dialog = new QDialog(this);
  dialog->setAttribute(Qt::WA_DeleteOnClose);
  dialog->setWindowTitle(tr("Technical Details"));
  dialog->setObjectName("jobTechnical");
  auto* layout = new QVBoxLayout(dialog);
  auto* view = new QPlainTextEdit;
  view->setAccessibleName(dialog->windowTitle());
  view->setReadOnly(true);
  // Keep the original JSON lexemes, including numbers outside double range.
  const bool previousError = (j.state == State::queued || j.state == State::running) &&
                             j.error_json && *j.error_json != "null";
  const bool own = j.type == "asset.create" || j.type == "asset.files" || j.type == am::model_axis::job_type;
  if (own) {
    const auto& row = rows.entries[id];
    QStringList lines{row.title, label(j.state)};
    if (j.type == am::model_axis::job_type) {
      lines << tr("Asset: %1").arg(row.params["asset_id"].toString())
            << tr("Up axis: %1").arg(row.params["axis"].toString().replace("neg_", "-").toUpper());
      for (const auto& item : row.params["targets"].toArray()) lines << item.toObject()["file_id"].toString();
    }
    lines << window->fileActions->warnings(row);
    const auto files = row.params["sources"].toArray();
    if (!files.isEmpty()) lines << tr("Source files");
    for (const auto& file : files) lines << QDir::toNativeSeparators(file.toObject()["path"].toString());
    view->setPlainText(lines.join('\n'));
  } else view->setPlainText(tr("Job ID: %1\nType: %2\nParameters\n%3\nDecision\n%4\nResult\n%5\nError\n%6")
                         .arg(id, text(j.type), text(j.params_json), text(j.decision_json.value_or("null")),
                              text(j.result_json.value_or("null")), previousError ? QStringLiteral("null") : text(j.error_json.value_or("null"))));
  if (j.progress.unit == "bytes" && j.progress.done && j.progress.total)
    view->appendPlainText(tr("Bytes: %1 of %2").arg(*j.progress.done).arg(*j.progress.total));
  if (!own && previousError) {
    const int previous = j.attempt - (j.state == State::running ? 1 : 0);
    view->appendPlainText(tr("Previous attempt %1\n%2").arg(previous).arg(text(*j.error_json)));
  }
  layout->addWidget(view);
  auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close);
  auto* copy = buttons->addButton(tr("Copy"), QDialogButtonBox::ActionRole);
  connect(copy, &QPushButton::clicked, view, [view] { QApplication::clipboard()->setText(view->toPlainText()); });
  connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::close);
  layout->addWidget(buttons);
  dialog->resize(540, 400);
  dialog->show();
}

void JobCenter::installDock(QDockWidget* host) {
  auto* panel = new QWidget(host);
  auto* layout = new QVBoxLayout(panel);
  layout->setContentsMargins(6, 2, 6, 3);
  layout->setSpacing(2);
  empty = line(layout, tr("No active jobs"));
  empty->setObjectName("noActiveJobs");
  empty->setAlignment(Qt::AlignCenter);
  layout->setStretch(0, 1);
  dockScan = new ScanRow(panel);
  layout->addWidget(dockScan);
  for (auto* row : {dockScan, centerScan}) {
    connect(row->showPlan, &QPushButton::clicked, window, [this] { window->showImport(); });
    connect(row->cancel, &QPushButton::clicked, window, [this] {
      if (window->importing) window->importing->cancelScan();
    });
  }
  dockList = new QTreeWidget;
  dockList->setObjectName("activeJobs");
  dockList->setAccessibleName(tr("Active jobs"));
  dockList->setRootIsDecorated(false);
  dockList->setAlternatingRowColors(true);
  dockList->setHeaderLabels({tr("Job"), tr("State"), tr("Control"), tr("Action")});
  dockList->setHeaderHidden(true);
  jobColumns(dockList);
  dockList->header()->setSectionResizeMode(1, QHeaderView::Stretch);
  // Job and State share the space left by the action buttons.
  dockList->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
  dockList->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
  // A narrow window adds the bar below the rows.
  connect(dockList->horizontalScrollBar(), &QScrollBar::rangeChanged, this, &JobCenter::sizeDock, Qt::QueuedConnection);
  dockList->setContextMenuPolicy(Qt::CustomContextMenu);
  connect(dockList, &QWidget::customContextMenuRequested, this, [this](QPoint p) { contextActions(dockList, p); });
  connect(dockList, &QTreeWidget::itemActivated, this,
          [this](auto* item) { openCenter(item->data(0, Qt::UserRole).toString()); });
  layout->addWidget(dockList, 1);
  auto* header = static_cast<QHBoxLayout*>(host->titleBarWidget()->layout());
  dockNotice = new QLabel;
  dockNotice->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
  header->insertWidget(1, dockNotice, 1);
  auto* open = new QPushButton(tr("Open Job Center…"));
  open->setObjectName("openJobCenter");
  connect(open, &QPushButton::clicked, this, [this] { openCenter(); });
  connect(window, &MainWindow::libraryReady, open, [open] { open->setEnabled(true); });
  open->setEnabled(false);
  // Framed, so that it reads as a button. The title row keeps its height.
  open->setFixedHeight(open->fontMetrics().height() + 6);
  header->insertWidget(2, open);
  for (auto* button : host->titleBarWidget()->findChildren<QToolButton*>())
    button->setFocusPolicy(Qt::ClickFocus);
  host->setWidget(panel);
  running = new QToolButton;
  running->setObjectName("jobProgress");
  running->setAccessibleName(tr("Show running jobs"));
  running->setAutoRaise(true);
  connect(running, &QToolButton::clicked, window, &MainWindow::showJobs);
  window->statusBar()->addPermanentWidget(running);
  updateDock();
}
void JobCenter::showScan() {
  const bool show = centerScan->present && filters->checkedId() <= 1;
  centerScan->setVisible(show);
  emptyTable->setVisible(visible.empty() && (!show || !search->text().trimmed().isEmpty()));
}

void JobCenter::setImportActivity(const ImportActivity& state) {
  if (!dockScan) return;
  const auto height = dockScan->present ? dockScan->sizeHint().height() : 0;
  dockScan->display(state);
  dockScan->setVisible(dockScan->present);
  centerScan->display(state);
  showScan();
  if (height != (dockScan->present ? dockScan->sizeHint().height() : 0)) sizeDock();
}

void JobCenter::updateDock() {
  if (!dockList) return;
  auto selectedId = dockList->currentItem() ? dockList->currentItem()->data(0, Qt::UserRole).toString() : QString{};
  auto scroll = dockList->verticalScrollBar()->value();
  QString focusedId, focusedAction;
  if (auto* focus = qobject_cast<QPushButton*>(dockList->focusWidget())) {
    focusedId = focus->property("jobId").toString();
    focusedAction = focus->text();
  }
  dockList->setUpdatesEnabled(false);
  dockItems.clear();
  dockList->clear();
  QStringList questions, active, queue;
  for (const auto& id : rows.order) {
    const auto& j = rows.entries[id].job;
    if (job_finished(j.state) && !(j.type == "library.backup" && rows.entries[id].attention)) continue;
    if (j.state == State::needs_decision)
      questions << id;
    else if (j.state == State::running)
      active << id;
    else if (!j.parent_id || j.state != State::queued)
      queue << id;
  }
  current = active.value(0);
  running->setVisible(!current.isEmpty());
  auto* flag = window->indicator;
  const auto caption = tr("Needs an answer: %1").arg(questions.size());
  if (!questions.isEmpty() && flag->text() != caption) window->recordMessage(caption);
  flag->setText(caption);
  flag->setVisible(!questions.isEmpty());
  dockNotice->setText(windowReady ? blocked : QString{});
  dockNotice->setToolTip(dockNotice->text());
  for (const auto& id : questions + active + queue) {
    const auto& job = rows.entries[id].job;
    const auto& row = rows.entries[id];
    auto* item = new QTreeWidgetItem(dockList, {title(id)});
    dockItems.insert(id, item);
    item->setIcon(1, symbol(iconState(row)));
    item->setData(0, Qt::UserRole, id);
    setProgress(item, id);
    auto add = [&](int column, QString caption, bool write, auto handler) {
      auto* b = new QPushButton(caption);
      b->setEnabled(!write || (writable() && !pending));
      if (!b->isEnabled()) b->setToolTip(pending ? tr("A job command is in progress.") : blocked);
      b->setAccessibleName(caption + " " + title(id));
      b->setProperty("jobId", id);
      item->setSizeHint(column, b->sizeHint());
      dockList->setItemWidget(item, column, b);
      if (id == focusedId && caption == focusedAction && b->isEnabled()) b->setFocus();
      connect(b, &QPushButton::clicked, this, handler);
    };
    if (job.state == State::running)
      add(2, tr("Pause"), true, [this, id] { control(id, "pause"); });
    if (job.state == State::paused)
      add(2, tr("Resume"), true, [this, id] { control(id, "resume"); });
    const bool ask = job.state == State::needs_decision;
    add(3, ask ? tr("Answer…") : tr("Details…"), ask, [this, id] { openCenter(id); });
    if (id == selectedId) dockList->setCurrentItem(item);
    if (id == current) updateProgress(id);
  }
  sizeDock();
  dockList->verticalScrollBar()->setValue(scroll);
  dockList->setUpdatesEnabled(true);
}

int JobCenter::dockLimit() const {
  return window->activeJobsHeight ? window->activeJobsHeight : window->height() / 5;
}
// The panel is as tall as its rows, up to the height that the user gave it.
void JobCenter::sizeDock() {
  if (!dockList) return;
  auto* panel = dockList->parentWidget();
  auto* dock = qobject_cast<QDockWidget*>(panel->parentWidget());
  const bool idle = dockItems.isEmpty() && !dockScan->present;
  const bool expand = !dockItems.isEmpty() && dockList->isHidden();
  dock->findChild<QPushButton*>("openJobCenter")->setFocusPolicy(idle ? Qt::ClickFocus : Qt::StrongFocus);
  dockList->setVisible(!dockItems.isEmpty());
  empty->setVisible(idle);
  const auto margins = panel->layout()->contentsMargins();
  int content = idle ? empty->sizeHint().height() : 0;
  if (!dockItems.isEmpty()) {
    content = 2 * dockList->frameWidth();
    if (dockList->horizontalScrollBar()->maximum() > 0) content += dockList->horizontalScrollBar()->sizeHint().height();
    int least = content;
    for (int i = 0; i < dockList->topLevelItemCount(); ++i) {
      const int row = dockList->sizeHintForRow(i);
      content += row;
      if (i == 0) least += row;  // The first job stays whole at any window size.
    }
    dockList->setMinimumHeight(least);
  }
  if (dockScan->present) {
    const int height = dockScan->heightForWidth(panel->width() - margins.left() - margins.right());
    content += height > 0 ? height : dockScan->sizeHint().height();
    if (!dockItems.isEmpty()) content += panel->layout()->spacing();
  }
  content += margins.top() + margins.bottom();
  // A floating or tabbed panel shares no height with the catalog.
  const bool free = dock->isFloating() || !window->tabifiedDockWidgets(dock).isEmpty();
  panel->setMaximumHeight(free && !idle ? QWIDGETSIZE_MAX : content);
  if (idle) dockTarget = 0;
  if (idle || free) return;
  const int target = std::min(dockLimit(), content + dock->titleBarWidget()->sizeHint().height());
  // Resizing the window right after a request can drop it.
  if (expand || target != dockTarget || dock->height() < target) window->resizeDocks({dock}, {target}, Qt::Vertical);
  dockTarget = target;
}
// At its full height the panel shows every row, so a higher limit stays in force.
void JobCenter::dockDragged() {
  if (!dockList || (dockItems.isEmpty() && !dockScan->present)) return;
  const auto* panel = dockList->parentWidget();
  const int height = static_cast<QWidget*>(panel->parentWidget())->height();
  window->activeJobsHeight = panel->height() < panel->maximumHeight() ? height : std::max(dockLimit(), height);
  dockTarget = height;
}

void JobCenter::retentionChanged(int days) {
  historyDays->store(days);
  if (isVisible()) fill();
}
std::function<std::string()> JobCenter::cutoff() const {
  return [days = historyDays] {
    int n = days->load();
    if (!n) return std::string{};
    auto at = QDateTime::currentDateTimeUtc().addDays(-n);
    if (!at.isValid() || at.date().year() < 1) return std::string{};
    return at.toString(Qt::ISODate).toStdString();
  };
}
// Match StateJobStore::clean_history on the full snapshot, before display
// filtering and grouping. The historyEligibility test compares both paths.
bool hasClearableJobs(const JobSnapshot& snapshot) {
  const auto ready = [](const auto& job) {
    return job_terminal(job.state) && job.finished_at && !job_result_has_errors(job);
  };
  QSet<QString> protectedRoots;
  for (const auto& row : snapshot.entries)
    if (row.job.parent_id && !ready(row.job)) protectedRoots.insert(text(*row.job.parent_id));
  for (const auto& row : snapshot.entries)
    if (!row.job.parent_id && row.job.type != "import.run" &&
        !protectedRoots.contains(text(row.job.job_id)) && ready(row.job)) return true;
  return false;
}

void JobCenter::updateClear() {
  const bool any = hasClearableJobs(rows);
  if (any && notice->text() == tr("There are no finished jobs to clear.")) {
    notice->clear();
    notice->hide();
  }
  clear->setEnabled(any && writable() && !pending);
  clear->setToolTip(!any ? tr("There are no finished jobs to clear.") :
                    pending ? tr("Wait for the current operation to finish.") : blocked);
}

void JobCenter::clearFinished() {
  if (!writable() || pending) return;
  auto selection = std::make_shared<std::vector<std::string>>();
  dispatch(
      [selection](app::WindowOwner& owner) -> am::Result<void> {
        auto preview = owner.clear_history(*selection, true);
        if (!preview) return preview.error();
        return {};
      },
      [this, selection] {
        if (selection->empty()) {
          notice->setText(tr("There are no finished jobs to clear."));
          notice->show();
          return;
        }
        if (!rules::ask(this, "clearHistory", tr("Clear Finished Jobs"),
            tr("Remove %Ln finished jobs from history?", nullptr, int(selection->size())),
            tr("Imports and jobs with errors will stay."), tr("Remove"))) return;
        if (!writable()) { window->warn(blocked); return; }
        auto empty = std::make_shared<bool>(false);
        dispatch([selection, empty](app::WindowOwner& active) -> am::Result<void> {
          auto removed = active.clear_history(*selection, false);
          if (!removed) return removed.error();
          *empty = *removed == 0;
          return {};
        }, [this, empty] {
          if (!*empty) return;
          notice->setText(tr("There are no finished jobs to clear."));
          notice->show();
        });
      });
}
JobWaitDialog::JobWaitDialog(QWidget* parent, QString title, QString pauseText) : QDialog(parent) {
  setObjectName("waitJobs");
  setWindowTitle(title.isEmpty() ? tr("Closing When Jobs Finish") : title);
  setModal(true);
  auto* layout = new QVBoxLayout(this);
  activity = new QLabel;
  activity->setObjectName("closingActivity");
  activity->setTextFormat(Qt::PlainText);
  activity->setWordWrap(true);
  activity->setMinimumWidth(320);
  activity->setMaximumWidth(430);
  layout->addWidget(activity);
  rules::applySpacing(layout);
  bar = new QProgressBar;
  bar->setAccessibleName(windowTitle());
  bar->setTextVisible(false);
  bar->setRange(0, 0);
  layout->addWidget(bar);
  auto* buttons = new QDialogButtonBox;
  auto* pause = buttons->addButton(pauseText.isEmpty() ? tr("Pause and Close") : pauseText, QDialogButtonBox::AcceptRole);
  pause->setObjectName("pauseAndClose");
  auto* stay = buttons->addButton(tr("Stay"), QDialogButtonBox::RejectRole);
  stay->setObjectName("stayJobs");
  connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
  connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
  layout->addWidget(buttons);
  // Only inside the dialog do these last: Enter keeps the library open.
  stay->setDefault(true);
  stay->setFocus();
  rules::sizeToContents(*this, rules::questionWidth);
}
void JobWaitDialog::setActivity(const QString& value, int percent) {
  activity->setText(value.isEmpty() ? tr("Finishing jobs…") : value);
  bar->setRange(0, percent < 0 ? 0 : 100);
  if (percent >= 0) bar->setValue(percent);
}

int JobCenter::activityPercent() const {
  return current.isEmpty() || !rows.entries.contains(current) ? -1 : percent(current);
}

bool JobCenter::drained() const {
  return !starting && !checkingBackup && !pending && !commands.activeThreadCount() && !queueWorker.activeThreadCount();
}

QString JobCenter::closingSummary(const QString& library, bool bulk) const {
  QSet<QString> active, queued;
  for (const auto& row : rows.entries) {
    const auto& job = row.job;
    if (job.state != State::running && job.state != State::queued) continue;
    const auto key = row.group.isEmpty() ? text(job.parent_id.value_or(job.job_id)) : "@" + row.group;
    if (job.state == State::running) active.insert(key);
    else if (!job.parent_id) queued.insert(key);
  }
  queued.subtract(active);
  QStringList list;
  if (!active.empty()) list << tr("%1 running").arg(active.size());
  if (!queued.empty()) list << tr("%1 queued").arg(queued.size());
  if (list.isEmpty()) return bulk ? tr("Preparing changes in “%1”.").arg(library) : tr("Finishing work in “%1”.").arg(library);
  return tr("Jobs in “%1” — %2.").arg(library, list.join(", "));
}
QString JobCenter::activity() const {
  if (!current.isEmpty() && rows.entries.contains(current)) return title(current) + " · " + progressLabel(current);
  for (const auto& id : rows.order) {
    const auto state = rows.entries.constFind(id)->job.state;
    if (state == State::queued || state == State::waiting_resources || state == State::running)
      return title(id) + " · " + progressLabel(id);
  }
  return {};
}

bool JobCenter::hasWork() const {
  if (!writable()) return false;
  if (starting || pending) return true;
  for (const auto& row : rows.entries) {
    const auto& job = row.job;
    if (job.state == State::running) return true;
    if (job.state != State::queued || job.parent_id) continue;
    const auto parts = children.value(text(job.job_id));
    // A released parent with only unresolved children has no runnable work.
    if (parts.isEmpty() ||
        std::all_of(parts.begin(), parts.end(),
                    [&](const auto& part) { return job_finished(rows.entries.constFind(part)->job.state); }) ||
        std::any_of(parts.begin(), parts.end(),
                    [&](const auto& part) { return rows.entries.constFind(part)->job.state == State::queued; }))
      return true;
  }
  return false;
}
void JobCenter::verify() {
  if (!writable() || pending) return;
  filters->button(0)->setChecked(true);
  search->clear();
  openCenter();
  auto id = std::make_shared<QString>();
  dispatch(
      [id](app::WindowOwner& owner) -> am::Result<void> {
        am::contracts::JobSpec spec;
        spec.type = "library.verify";
        spec.params_json = R"({"level":"quick","include_trash":true})";
        auto ticket = owner.enqueue(spec);
        if (!ticket) return ticket.error();
        *id = text(ticket->id);
        return {};
      },
      [this, id] {
        if (isVisible() && rows.entries.contains(*id)) fill(*id);
      });
}
bool JobCenter::copying() const {
  return std::any_of(rows.entries.cbegin(), rows.entries.cend(), [](const JobRow& row) {
    return row.job.type == "library.backup" &&
           (row.job.state == State::running || row.job.state == State::queued);
  });
}

void JobCenter::pollBackup() {
  if (!writable() || checkingBackup || window->finishing || window->closed) return;
  checkingBackup = true;
  commands.start([this, source = window->owner] {
    auto result = source->poll_backup();
    QMetaObject::invokeMethod(this, [this, weak = std::weak_ptr(source), result = std::move(result)] {
      if (!windowReady || !window->owner || window->owner != weak.lock()) return;
      checkingBackup = false;
      if (window->finishing) return;
      if (!result) window->warn(guiMessage(result.error()), result.error().message_id);
      else if (*result) {
        window->statusBar()->showMessage(tr("Scheduled backup started"), rules::notificationMs);
        window->readLibrary(true);
      }
    });
  });
}

void JobCenter::startQueue(bool submitted) {
  if (!writable()) return;
  if (starting) {
    again |= submitted;
    return;
  }
  if (!submitted && std::none_of(rows.entries.cbegin(), rows.entries.cend(), [](const JobRow& row) {
        return row.job.state == State::queued || row.job.state == State::running ||
               row.job.state == State::waiting_resources;
      }))
    return;
  starting = true;
  running->setText(tr("Continuing jobs…"));
  running->show();
  queueWorker.start([this, source = window->owner] {
    auto done = source->run_queue();
    QMetaObject::invokeMethod(this, [this, weak = std::weak_ptr(source), done = std::move(done)] {
      if (!windowReady || !window->owner || window->owner != weak.lock()) return;
      starting = false;
      if (window->finishing) return;
      if (std::exchange(again, false)) startQueue(true);
      if (!done) emit queueFailed(guiMessage(done.error()));
      if (!done) window->warn(guiMessage(done.error()), done.error().message_id);
      window->readLibrary(true);
    });
  });
}
void JobCenter::join() {
  commands.waitForDone();
  queueWorker.waitForDone();
}
