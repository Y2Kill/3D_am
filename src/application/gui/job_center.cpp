
#include "job_center.hpp"
#include <QApplication>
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
#include <QMessageBox>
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
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>
#include <tuple>

#include "catalog.hpp"
#include "search.hpp"
#include "translations.hpp"
#include "window.hpp"

QString localTime(const QString& iso) {
  return QDateTime::fromString(iso, Qt::ISODate).toLocalTime().toString("yyyy-MM-dd HH:mm");
}

namespace {
using State = am::contracts::JobState;
QString text(const std::string& value) { return QString::fromStdString(value); }
QString when(const std::optional<std::string>& s) {
  if (!s) return QStringLiteral("—");
  return localTime(text(*s));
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
      return JobCenter::tr("Needs decision");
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
  if (current.order != fresh.order || current.entries.size() != fresh.entries.size()) return false;
  auto values = [](const JobRow& row) {
    const auto& j = row.job;
    return std::tie(j.job_id, j.type, j.params_json, j.parent_id, j.state, j.priority, j.position, j.attempt,
                    j.progress.done, j.progress.total, j.progress.unit, j.progress.stage, j.decision_json,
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
  if (!row.backupResult.isEmpty() && row.job.state == State::succeeded && row.attention)
    return State::resource_error;  // Warning symbol. The stored job state remains succeeded.
  return row.job.state;
}
QIcon makeSymbol(State s, const QPalette& palette) {
  using S = QStyle;
  auto icon = S::SP_MessageBoxWarning;
  switch (s) {
    case State::paused:
      icon = S::SP_MediaPause;
      break;
    case State::running:
      icon = S::SP_MediaPlay;
      break;
    case State::queued:
      icon = S::SP_ArrowRight;
      break;
    case State::succeeded:
      icon = S::SP_DialogApplyButton;
      break;
    case State::cancelled:
      icon = S::SP_DialogCancelButton;
      break;
    case State::needs_decision:
      icon = S::SP_MessageBoxQuestion;
      break;
    case State::failed:
      icon = S::SP_MessageBoxCritical;
      break;
    default:
      break;
  }
  auto base = qApp->style()->standardIcon(icon);
  if (s != State::queued && s != State::running && s != State::paused) return base;
  QIcon tinted;
  const auto size = qApp->style()->pixelMetric(S::PM_SmallIconSize);
  for (const auto mode : {QIcon::Normal, QIcon::Selected}) {
    auto mask = base.pixmap(QSize(size, size), qApp->devicePixelRatio());
    QPainter painter(&mask);
    painter.setCompositionMode(QPainter::CompositionMode_SourceIn);
    painter.fillRect(mask.rect(), palette.color(mode == QIcon::Selected ? QPalette::HighlightedText : QPalette::Text));
    painter.end();
    tinted.addPixmap(mask, mode);
  }
  return tinted;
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
  l->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
  l->setWordWrap(true);
  auto font = l->font();
  font.setBold(bold);
  l->setFont(font);
  layout->addWidget(l);
  return l;
}
constexpr int pageSize = 100;  // Presentation hypothesis, not a storage limit.
}  // namespace
JobCenter::JobCenter(MainWindow* parent) : QDialog(parent, Qt::Window), window(parent) {
  setObjectName("jobCenter");
  setWindowTitle(tr("Job Center"));
  setMinimumSize(640, 480);
  resize(1000, 680);
  commands.setMaxThreadCount(1);
  auto* main = new QVBoxLayout(this);
  auto* tools = new QHBoxLayout;
  search = new QLineEdit;
  search->setObjectName("jobSearch");
  search->setPlaceholderText(tr("Search jobs, sources and assets"));
  search->setAccessibleName(search->placeholderText());
  search->setClearButtonEnabled(true);
  auto* shortcut = new QShortcut(QKeySequence::Find, this);
  connect(shortcut, &QShortcut::activated, this, [this] {
    search->setFocus();
    search->selectAll();
  });
  tools->addWidget(search, 1);
  older = new QCheckBox(tr("Show older imports"));
  older->hide();
  tools->addWidget(older);
  clear = new QPushButton(tr("Clear finished…"));
  clear->setObjectName("clearJobs");
  connect(clear, &QPushButton::clicked, this, &JobCenter::clearFinished);
  tools->addWidget(clear);
  main->addLayout(tools);
  notice = line(main, {});
  notice->setObjectName("jobNotice");
  notice->hide();
  auto* body = new QHBoxLayout;
  filters = new QListWidget;
  filters->setObjectName("jobFilters");
  filters->setAccessibleName(tr("Job filters"));
  filters->addItems({tr("All"), tr("Active"), tr("Needs decision"), tr("Attention"), tr("History")});
  filters->setCurrentRow(0);
  filters->setFixedWidth(filters->sizeHintForColumn(0) + 18);
  filters->setSpacing(2);
  body->addWidget(filters);
  auto* split = new QSplitter;
  split->setChildrenCollapsible(false);
  body->addWidget(split, 1);
  tree = new QTreeWidget;
  tree->setObjectName("jobTable");
  tree->setAccessibleName(tr("Jobs"));
  tree->setHeaderLabels({tr("Status"), tr("Job"), tr("Progress"), tr("Started"), tr("Ended")});
  tree->setUniformRowHeights(true);
  tree->setAlternatingRowColors(true);
  tree->header()->setStretchLastSection(false);
  tree->setColumnWidth(0, std::max(160, tree->fontMetrics().horizontalAdvance(tr("Complete · source damage")) + 48));
  tree->setIndentation(14);
  tree->setColumnWidth(1, 197);
  tree->setColumnWidth(2, 122);
  tree->setColumnWidth(3, 135);
  tree->setColumnWidth(4, 135);
  tree->setMinimumWidth(185);
  split->addWidget(tree);
  auto* scroll = new QScrollArea;
  scroll->setWidgetResizable(true);
  scroll->setMinimumWidth(218);
  scroll->setObjectName("jobDetails");
  auto* panel = new QWidget;
  details = new QVBoxLayout(panel);
  details->setAlignment(Qt::AlignTop);
  heading = line(details, tr("Select a job"), true);
  heading->setObjectName("jobHeading");
  progressText = line(details, {});
  progress = new QProgressBar;
  progress->setAccessibleName(tr("Job progress"));
  progress->setTextVisible(false);
  progress->setMaximumHeight(10);
  details->addWidget(progress);
  scroll->setWidget(panel);
  split->addWidget(scroll);
  split->setSizes({520, 305});
  main->addLayout(body, 1);
  count = line(main, {});
  count->setObjectName("jobCount");
  connect(filters, &QListWidget::currentRowChanged, this, [this] { fill(); });
  connect(search, &QLineEdit::textChanged, this, [this] { fill(); });
  connect(older, &QCheckBox::toggled, this, [this] { fill(); });
  connect(tree, &QTreeWidget::currentItemChanged, this, [this] { describe(); });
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
  lastEvent.clear();
  pending = false;
  repaintJobs.stop();
  refreshRows();
}
QIcon JobCenter::symbol(State state) {
  auto it = symbols.constFind(state);
  if (it != symbols.cend()) return *it;
  return *symbols.insert(state, makeSymbol(state, palette()));
}

void JobCenter::changeEvent(QEvent* event) {
  QDialog::changeEvent(event);
  if (event->type() != QEvent::PaletteChange && event->type() != QEvent::StyleChange) return;
  symbols.clear();
  auto recolor = [this](const auto& view) {
    for (auto it = view.cbegin(); it != view.cend(); ++it) {
      auto row = rows.entries.constFind(primary(it.key()));
      if (row != rows.entries.cend()) it.value()->setIcon(0, symbol(iconState(*row)));
    }
  };
  recolor(items);
  recolor(dockItems);
  if (auto* list = findChild<QListWidget*>("jobParts")) {
    for (int i = 0; i < list->count(); ++i) {
      auto* item = list->item(i);
      auto row = rows.entries.constFind(item->data(Qt::UserRole).toString());
      if (row != rows.entries.cend()) item->setIcon(symbol(iconState(*row)));
    }
  }
}

void JobCenter::hideEvent(QHideEvent* e) {
  if (!window->options.safe && !window->closed && window->config.canSave(File::ui) &&
      !window->config.problems.contains(File::ui)) {
    window->config.data.job_geometry = saveGeometry().toBase64().toStdString();
    window->save(File::ui);
  }
  QDialog::hideEvent(e);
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
  if (poll) rows.schedule = fresh.schedule;
  if (poll && windowReady == window->hasLibrary() && blocked == reason && sameRows(rows, fresh)) return;
  windowReady = window->hasLibrary();
  blocked = reason;
  clear->setEnabled(writable() && !pending);
  notice->setText(blocked);
  notice->setVisible(!blocked.isEmpty());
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
    filters->setCurrentRow(questions ? 2 : 0);
    if (questions)
      for (const auto& key : rows.order)
        if (rows.entries[key].job.state == State::needs_decision) {
          id = key;
          break;
        }
  }
  fill(id);
  show();
  raise();
  activateWindow();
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
    if (e.import_progress && !e.import_progress->source.empty())
      it->title = it->source = text(e.import_progress->source);
    if (selected() == id) heading->setText(title(id) + "\n" + label(it->job.state));
    updateProgress(id);
    emit activityChanged();
    return;
  }
  if (it == rows.entries.end()) rows.order.append(id);
  auto source = it == rows.entries.end() ? QString{} : it->source;
  rows.entries.insert(id, describeJob(e.job, source));
  if (e.kind == am::jobs::EventKind::finished && e.job.type == "metadata.bulk" && !window->finishing) {
    window->catalog->model->checkIndex();
    window->catalog->searchBar->refreshIndex();
  }
  if (!repaintJobs.isActive()) repaintJobs.start(0);
}
QString JobCenter::selected() const {
  return tree->currentItem() ? tree->currentItem()->data(0, Qt::UserRole).toString() : QString{};
}
QStringList JobCenter::family(const QString& id) const {
  if (groups.contains(id)) return groups.value(id);
  auto list = children.value(id);
  list.prepend(id);
  return list;
}
void JobCenter::refreshRows() {
  children.clear();
  groups.clear();
  for (const auto& id : rows.order) {
    auto& row = rows.entries[id];
    if (row.job.parent_id) children[text(*row.job.parent_id)].append(id);
    if (!row.group.isEmpty()) groups["@" + row.group].append(id);
  }
  updateDock();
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
    }
    fields.removeDuplicates();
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
    n = row.params["items"].toArray().size();
    if (row.invalid || row.title.isEmpty()) return tr("Bulk edit");
    return n == 1 ? tr("Edit 1 asset · %1").arg(row.title) : tr("Edit %1 assets · %2").arg(n).arg(row.title);
  }
  return row.title;
}
QString JobCenter::progressLabel(const QString& id) const {
  const auto list = groups.contains(id) ? groups.value(id) : children.value(id);
  if (!list.isEmpty()) {
    const auto done = std::count_if(list.begin(), list.end(),
                                    [&](const auto& k) { return job_finished(rows.entries.constFind(k)->job.state); });
    return tr("%1 of %2").arg(done).arg(list.size());
  }
  const auto& row = rows.entries.constFind(id).value();
  if (!row.backupResult.isEmpty()) {
    if (row.job.state == State::failed) return row.warnings.value(0, tr("No backup published"));
    const auto copied = row.result["assets"].toInteger();
    return copied == 1 ? tr("One asset copied") : tr("%1 assets copied").arg(copied);
  }
  const auto& p = row.job.progress;
  QString value = text(p.stage);
  if (p.done && p.total)
    value = tr("%1 of %2").arg(*p.done).arg(*p.total);
  else if (value.isEmpty())
    value = label(row.job.state);
  if (row.rate > 0 && std::isfinite(row.rate) && row.job.state == State::running) {
    value += tr(" · %1 %2/s").arg(row.rate, 0, 'g', 3).arg(text(p.unit));
    if (p.done && p.total && *p.total >= *p.done) {
      const auto seconds = std::ceil(double(*p.total - *p.done) / row.rate);
      if (std::isfinite(seconds)) value += tr(" · ≈ %1 s left").arg(seconds);
    }
  }
  return value;
}
void JobCenter::fill(QString select) {
  const QSignalBlocker block(tree);
  const QSignalBlocker noScroll(tree->verticalScrollBar());
  const bool navigate = !select.isEmpty();
  if (!navigate) select = selected();
  const int scroll = tree->verticalScrollBar()->value();
  const int horizontal = tree->horizontalScrollBar()->value();
  const int loaded = tree->topLevelItemCount();
  QSet<QString> expanded;
  for (auto it = items.cbegin(); it != items.cend(); ++it)
    if (it.value()->isExpanded()) expanded.insert(it.key());
  const auto needle = search->text().trimmed();
  const auto filter = filters->currentRow();
  const auto before = cutoff()();
  older->setVisible(filter == 4 && !before.empty());
  visible.clear();
  QSet<QString> seen;
  for (const auto& key : rows.order) {
    const auto& r = rows.entries[key];
    if (r.job.parent_id) continue;
    auto id = r.group.isEmpty() ? key : "@" + r.group;
    if (seen.contains(id)) continue;
    seen.insert(id);
    bool active = false, ask = false, attention = false;
    bool found = needle.isEmpty() || title(id).contains(needle, Qt::CaseInsensitive);
    for (const auto& child : family(id)) {
      const auto& row = rows.entries[child];
      active |= !job_finished(row.job.state);
      ask |= row.job.state == State::needs_decision;
      attention |= row.attention;
      found |= row.title.contains(needle, Qt::CaseInsensitive) || row.source.contains(needle, Qt::CaseInsensitive);
    }
    if (filter == 4 && !older->isChecked() && !attention && r.job.type == "import.run" && r.job.finished_at &&
        *r.job.finished_at < before)
      continue;
    if (!found || (filter == 1 && !active) || (filter == 2 && !ask) || (filter == 3 && !attention) ||
        (filter == 4 && active))
      continue;
    visible << id;
  }
  if (filter == 4)
    std::reverse(visible.begin(), visible.end());
  else
    std::stable_partition(visible.begin(), visible.end(),
                          [this](const auto& id) { return !job_finished(rows.entries[primary(id)].job.state); });
  count->setText(visible.size() == 1 ? tr("1 job shown") : tr("%1 jobs shown").arg(visible.size()));
  tree->setUpdatesEnabled(false);
  items.clear();
  tree->clear();
  more(std::max(pageSize, loaded));
  const auto parent = rows.entries.value(select).job.parent_id;
  const bool keepSelection = visible.contains(parent ? text(*parent) : select);
  while ((navigate || keepSelection) && !items.contains(select) && tree->topLevelItemCount() < visible.size())
    more(tree->topLevelItemCount() + pageSize);
  for (const auto& id : expanded)
    if (items.contains(id)) items[id]->setExpanded(true);
  auto* target = items.value(select, tree->topLevelItem(0));
  if (target) {
    if (target->parent() && navigate) target->parent()->setExpanded(true);
    tree->setCurrentItem(target);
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
    item->setText(0, row.backupResult.isEmpty() ? label(job.state) : row.backupResult);
    item->setIcon(0, symbol(iconState(row)));
    item->setText(1, title(key));
    item->setText(2, progressLabel(key));
    item->setText(3, when(job.started_at));
    item->setText(4, when(job.finished_at));
    for (int i = 0; i < 5; ++i) item->setToolTip(i, item->text(i));
    return item;
  };
  for (int i = tree->topLevelItemCount(); i < limit && i < visible.size(); ++i) {
    const auto& id = visible.at(i);
    auto* item = add(id, nullptr);
    for (const auto& k : groups.contains(id) ? groups.value(id) : children.value(id)) add(k, item);
    if (filters->currentRow() == 2) item->setExpanded(true);
  }
}
void JobCenter::updateProgress(const QString& id) {
  if (auto* item = dockItems.value(id)) {
    item->setText(1, title(id));
    item->setText(2, progressLabel(id));
    item->setToolTip(2, item->text(2));
  }
  if (current == id) {
    auto value = title(id) + " · " + progressLabel(id);
    running->setText(running->fontMetrics().elidedText(value, Qt::ElideRight, 230));
    running->setToolTip(value);
  }
  if (auto* item = items.value(id)) {
    item->setText(1, title(id));
    item->setText(2, progressLabel(id));
    item->setToolTip(2, item->text(2));
  }
  if (!rows.entries.contains(id) || selected().isEmpty() || primary(selected()) != id) return;
  const auto& row = rows.entries[id];
  const auto& p = row.job.progress;
  progressText->setText(progressLabel(selected()));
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
  heading->setText(row.backupResult.isEmpty() ? title(key) + "\n" + label(j.state) : title(key));
  updateProgress(id);
  auto button = [&](QString name, QString caption, auto handler, bool mutate = true) {
    auto* b = new QPushButton(caption);
    b->setAutoDefault(false);
    b->setObjectName("job" + name);
    b->setAccessibleName(caption);
    b->setEnabled(!mutate || (writable() && !pending));
    connect(b, &QPushButton::clicked, this, handler);
    layout->addWidget(b);
    return b;
  };
  auto allowed = [&](std::string_view verb) { return job_action_allowed(j.state, verb); };
  if (allowed("answer")) {
    const auto kind = row.decision["kind"].toString();
    auto prompt = guiMessage(kind.toStdString());
    if (kind == "probe") prompt = tr("Continue the test job?");
    line(layout, prompt, true)->setObjectName("jobQuestion");
    if (prompt == kind) {
      auto* dataView = new QPlainTextEdit(text(j.decision_json.value_or("{}")));
      dataView->setReadOnly(true);
      dataView->setAccessibleName(tr("Question data"));
      dataView->setMaximumHeight(120);
      layout->addWidget(dataView);
    } else if (kind == "am.import.run.asset_in_trash")
      line(layout, tr("Skip leaves the asset in Trash. Retry checks its location again."));
    else if (kind == "am.import.run.ready_conflict")
      line(layout, tr("Skip leaves the existing asset unchanged."));
    else if (kind == "am.import.run.child_decision")
      line(layout, tr("Retry checks the import again after you resolve the asset questions."));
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
    line(layout, guiMessage("am.import.run.child_decision"), true)->setObjectName("jobPastQuestion");
    QStringList choices;
    for (const auto& option : row.decision["options"].toArray())
      if (option.isString()) choices.append(answerLabel(row.decision["kind"].toString(), option.toString()));
    line(layout, choices.join(", "))->setObjectName("jobPastOptions");
  }
  if (!row.backupResult.isEmpty()) {
    auto* outcome = new QHBoxLayout;
    auto* marker = new QLabel;
    marker->setPixmap(symbol(iconState(row)).pixmap(style()->pixelMetric(QStyle::PM_LargeIconSize)));
    outcome->addWidget(marker);
    auto* description = new QLabel(row.backupResult);
    description->setObjectName("backupOutcome");
    description->setWordWrap(true);
    auto font = description->font();
    font.setBold(true);
    description->setFont(font);
    outcome->addWidget(description, 1);
    layout->addLayout(outcome);
    if (j.state == State::failed) line(layout, tr("No backup was published."));
    else {
      const auto missing = row.result["failed"].toArray();
      const auto damaged = row.result["known_source_damage"].toArray();
      if (!damaged.isEmpty()) line(layout, tr("The original assets were already damaged. Their bytes were copied."));
      if (!missing.isEmpty() || !damaged.isEmpty()) {
        auto* list = new QListWidget;
        list->setObjectName("backupLosses");
        list->setAccessibleName(tr("Missing or damaged assets"));
        for (const auto& value : missing) {
          const auto item = value.toObject();
          list->addItem(tr("Missing · %1 · %2").arg(item["asset_id"].toString(), item["code"].toString()));
        }
        for (const auto& value : damaged) list->addItem(tr("Source damage · %1").arg(value.toString()));
        list->setMinimumHeight(list->fontMetrics().height() * 3);
        list->setMaximumHeight(list->fontMetrics().height() * 8);
        list->setWordWrap(true);
        list->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
        list->setTextElideMode(Qt::ElideNone);
        layout->addWidget(list);
      }
    }
    line(layout, row.result["path"].toString(row.source));
  } else if (!row.source.isEmpty() && row.source != row.title) line(layout, row.source);
  for (const auto& problem : row.warnings) line(layout, problem);
  if (row.backupResult.isEmpty() && row.attention && row.warnings.empty() && job_finished(j.state)) line(layout, tr("Some assets need attention."));
  if (j.type == "library.verify" && j.state == State::succeeded)
    line(layout, tr("%1 checked · %2 corrupt · %3 unreadable · %4 unsupported")
                     .arg(row.result["checked"].toInteger())
                     .arg(row.result["corrupt"].toInteger())
                     .arg(row.result["unreadable"].toInteger())
                     .arg(row.result["unsupported"].toInteger()));
  line(layout, tr("Started  %1\nEnded    %2").arg(when(j.started_at), when(j.finished_at)));
  const auto parts = groups.contains(key) ? groups.value(key) : children.value(id);
  QStringList failed;
  bool settled = true;
  for (const auto& part : parts) {
    auto state = rows.entries[part].job.state;
    if (!job_finished(state)) settled = false;
    if (state == State::failed) failed << part;
  }
  auto perform = [&](const QString& verb, QString caption) {
    button(verb, caption, [this, id, verb] { control(id, verb); });
  };
  if (allowed("pause")) perform("pause", tr("Pause"));
  if (allowed("resume")) perform("resume", j.state == State::paused ? tr("Resume") : tr("Try now"));
  if (allowed("retry") && (!j.parent_id || (rows.entries.contains(text(*j.parent_id)) &&
                                            !job_terminal(rows.entries[text(*j.parent_id)].job.state))))
    perform("retry", failed.isEmpty() || groups.contains(key) ? tr("Retry") : tr("Retry failed"));
  if (!failed.isEmpty() && !groups.contains(key) && !job_finished(j.state) && !allowed("retry"))
    button("retryFailed", tr("Retry failed"), [this, failed] {
      dispatch([failed](auto& owner) -> am::Result<void> {
        for (const auto& child : failed) {
          auto applied = owner.control("retry", child.toStdString());
          if (!applied) return applied;
        }
        return {};
      });
    });
  if (allowed("cancel")) perform("cancel", tr("Cancel"));
  if (allowed("move") && !j.parent_id) {
    if (!neighbour(id, -1).isEmpty()) perform("up", tr("Move up"));
    if (!neighbour(id, 1).isEmpty()) perform("down", tr("Move down"));
  }
  if (allowed("result") && !(j.type == "library.backup" && j.state == State::failed)) button("result", tr("Show result"), [this, key] { result(key, false); }, false);
  if (!row.errors.empty() || !failed.empty())
    button("select", tr("Select in catalog"), [this, key] { result(key, true); }, false);
  if (allowed("remove") && settled && !j.parent_id && !groups.contains(key))
    perform("remove", tr("Remove from history"));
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
        tree->setCurrentItem(target);
      }
    };
    connect(list, &QListWidget::itemActivated, this, pick);
    connect(list, &QListWidget::itemClicked, this, pick);
    layout->addWidget(list);
  }
  button("technical", tr("Technical details…"), [this, id] { technical(id); }, false);
  actions->show();
  if (focusedId == id && !focusedAction.isEmpty())
    if (auto* focus = actions->findChild<QWidget*>(focusedAction); focus && focus->isEnabled()) focus->setFocus();
}
void JobCenter::control(QString id, QString verb) {
  if (!writable() || pending || !rows.entries.contains(id)) return;
  const auto row = rows.entries.value(id);
  auto type = row.job.type;
  QString warning;
  if ((verb == "resume" || verb == "retry") && row.params["action"].toString() == "purge")
    warning = tr("Continue permanently deleting the remaining assets? This cannot be undone.");
  if (verb == "remove")
    warning = type == "import.run"
                  ? tr("Remove this import from history? Running the same plan again can create duplicate assets.")
                  : tr("Remove this job and its children from history? Saved files will stay in place.");
  if (verb == "pause" && type == "library.backup")
    warning = tr("Pause this backup? Copying will restart from a new snapshot.");
  if (verb == "cancel") {
    auto saved = row.assets;
    for (const auto& child : children.value(id)) saved.unite(rows.entries[child].assets);
    warning = tr("Cancel the remaining work?");
    if (type == "import.run")
      warning += "\n" + (saved.size() == 1 ? tr("1 imported asset stays in the library.")
                                           : tr("%1 imported assets stay in the library.").arg(saved.size()));
    else if (type == "metadata.bulk")
      warning += "\n" + tr("Changes already written to assets will stay in place.");
    else
      warning += "\n" + tr("Completed results will stay in place.");
  }
  if (!warning.isEmpty() && QMessageBox::question(this, tr("Job Center"), warning, QMessageBox::Yes | QMessageBox::No,
                                                  QMessageBox::No) != QMessageBox::Yes)
    return;
  // The confirmation may have run a nested event loop through another poll.
  if (!writable()) window->warn(blocked);
  if (!writable() || !rows.entries.contains(id) || rows.entries[id].job.state != row.job.state) return;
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
  clear->setEnabled(false);
  describe();
  commands.start([this, owner = window->owner, action = std::move(action), completed = std::move(completed)] {
    auto done = action(*owner);
    QMetaObject::invokeMethod(this, [this, source = std::weak_ptr(owner), done = std::move(done), completed] {
      if (!window->owner || window->owner != source.lock() || !windowReady) return;
      pending = false;
      clear->setEnabled(writable());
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
    if (!QDir::isAbsolutePath(path) || !QDir(path).exists() || !QDesktopServices::openUrl(QUrl::fromLocalFile(path)))
      QMessageBox::warning(this, tr("Job Center"), tr("The result folder is unavailable."));
    return;
  }
  QSet<QString> ids;
  for (const auto& part : family(key)) ids.unite(errors ? rows.entries[part].errors : rows.entries[part].assets);
  if (ids.empty()) {
    if (errors)
      QMessageBox::information(this, tr("Job Center"), tr("No matching assets are available in the catalog."));
    else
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
  dialog->setWindowTitle(tr("Technical details"));
  dialog->setObjectName("jobTechnical");
  auto* layout = new QVBoxLayout(dialog);
  auto* view = new QPlainTextEdit;
  view->setAccessibleName(dialog->windowTitle());
  view->setReadOnly(true);
  // Keep the original JSON lexemes, including numbers outside double range.
  view->setPlainText(tr("Job ID: %1\nType: %2\nParameters\n%3\nDecision\n%4\nResult\n%5\nError\n%6")
                         .arg(id, text(j.type), text(j.params_json), text(j.decision_json.value_or("null")),
                              text(j.result_json.value_or("null")), text(j.error_json.value_or("null"))));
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
  dockList = new QTreeWidget;
  dockList->setObjectName("activeJobs");
  dockList->setAccessibleName(tr("Active jobs"));
  dockList->setRootIsDecorated(false);
  dockList->setAlternatingRowColors(true);
  dockList->setHeaderLabels({tr("Status"), tr("Job"), tr("Progress"), tr("Action")});
  dockList->setHeaderHidden(true);
  dockList->header()->setStretchLastSection(false);
  dockList->header()->setSectionResizeMode(1, QHeaderView::Stretch);
  dockList->header()->setMinimumSectionSize(68);
  dockList->setColumnWidth(0, 129);
  dockList->setColumnWidth(2, 82);
  dockList->setColumnWidth(3, 80);
  dockList->setMinimumHeight(36);
  dockList->setContextMenuPolicy(Qt::CustomContextMenu);
  connect(dockList, &QWidget::customContextMenuRequested, this, [this](QPoint p) {
    auto* item = dockList->itemAt(p);
    if (!item) item = dockList->currentItem();
    if (!item) return;
    auto id = item->data(0, Qt::UserRole).toString();
    const auto state = rows.entries[id].job.state;
    QMenu menu(dockList);
    for (const auto* verb : {"pause", "cancel"})
      if (job_action_allowed(state, verb)) {
        auto* command = menu.addAction(QString(verb) == "pause" ? tr("Pause") : tr("Cancel"));
        command->setEnabled(writable() && !pending);
        connect(command, &QAction::triggered, this, [this, id, verb] { control(id, verb); });
      }
    if (!menu.isEmpty()) menu.exec(dockList->viewport()->mapToGlobal(p));
  });
  connect(dockList, &QTreeWidget::itemActivated, this,
          [this](auto* item) { openCenter(item->data(0, Qt::UserRole).toString()); });
  layout->addWidget(dockList, 1);
  auto* footer = new QHBoxLayout;
  dockNotice = new QLabel;
  dockNotice->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
  footer->addWidget(dockNotice, 1);
  auto* open = new QPushButton(tr("Open Job Center…"));
  open->setObjectName("openJobCenter");
  connect(open, &QPushButton::clicked, this, [this] { openCenter(); });
  connect(window, &MainWindow::libraryReady, open, [open] { open->setEnabled(true); });
  open->setEnabled(false);
  footer->addWidget(open);
  layout->addLayout(footer);
  panel->setFocusProxy(dockList);
  host->setWidget(panel);
  running = new QToolButton;
  running->setObjectName("jobProgress");
  running->setAccessibleName(tr("Show running jobs"));
  running->setAutoRaise(true);
  connect(running, &QToolButton::clicked, window, &MainWindow::showJobs);
  window->statusBar()->addPermanentWidget(running);
  updateDock();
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
  const auto caption = tr("Needs decision: %1").arg(questions.size());
  if (!questions.isEmpty() && flag->text() != caption) window->recordMessage(caption);
  flag->setText(caption);
  flag->setVisible(!questions.isEmpty());
  dockNotice->setText(windowReady ? blocked : QString{});
  dockNotice->setToolTip(dockNotice->text());
  for (const auto& id : questions + active + queue) {
    const auto& job = rows.entries[id].job;
    const auto& row = rows.entries[id];
    auto* item = new QTreeWidgetItem(dockList, {row.backupResult.isEmpty() ? label(job.state) : row.backupResult,
                                                title(id), progressLabel(id)});
    dockItems.insert(id, item);
    item->setIcon(0, symbol(iconState(row)));
    item->setData(0, Qt::UserRole, id);
    item->setToolTip(0, item->text(0));
    item->setToolTip(1, item->text(1));
    item->setToolTip(2, item->text(2));
    auto* open = new QPushButton(job.state == State::needs_decision ? tr("Answer…") : tr("Details…"));
    open->setEnabled(writable() || job.state != State::needs_decision);
    open->setAccessibleName(open->text() + " " + title(id));
    item->setSizeHint(3, open->sizeHint());
    open->setProperty("jobId", id);
    dockList->setItemWidget(item, 3, open);
    if (id == focusedId && open->text() == focusedAction && open->isEnabled()) open->setFocus();
    connect(open, &QPushButton::clicked, this, [this, id] { openCenter(id); });
    if (id == selectedId) dockList->setCurrentItem(item);
    if (id == current) updateProgress(id);
  }
  dockList->setVisible(!dockItems.isEmpty());
  empty->setVisible(dockItems.isEmpty());
  dockList->verticalScrollBar()->setValue(scroll);
  dockList->setUpdatesEnabled(true);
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
          QMessageBox::information(this, tr("Job Center"), tr("There are no finished jobs to clear."));
          return;
        }
        auto answer = QMessageBox::question(
            this, tr("Clear finished jobs"),
            selection->size() == 1 ? tr("Remove 1 finished job from history? Imports and jobs with errors will stay.")
                                   : tr("Remove %1 finished jobs from history? Imports and jobs with errors will stay.")
                                         .arg(selection->size()),
            QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
        if (answer == QMessageBox::Yes && !writable()) window->warn(blocked);
        if (answer == QMessageBox::Yes)
          dispatch([selection](app::WindowOwner& active) -> am::Result<void> {
            auto removed = active.clear_history(*selection, false);
            if (!removed) return removed.error();
            return {};
          });
      });
}
JobWaitDialog::JobWaitDialog(QWidget* parent) : QDialog(parent) {
  setObjectName("waitJobs");
  setWindowTitle(tr("Waiting for jobs to finish"));
  setWindowFlag(Qt::WindowCloseButtonHint, false);
  setModal(true);
  auto* layout = new QVBoxLayout(this);
  activity = new QLabel;
  activity->setObjectName("closingActivity");
  activity->setTextFormat(Qt::PlainText);
  activity->setWordWrap(true);
  activity->setMinimumWidth(320);
  activity->setMaximumWidth(430);
  layout->addWidget(activity);
  auto* bar = new QProgressBar;
  bar->setAccessibleName(windowTitle());
  bar->setRange(0, 0);
  layout->addWidget(bar);
  pause = new QPushButton(tr("Pause and close"));
  pause->setObjectName("pauseAndClose");
  layout->addWidget(pause, 0, Qt::AlignRight);
  connect(pause, &QPushButton::clicked, this, [this] {
    pause->setEnabled(false);
    activity->setText(tr("Pausing at the next safe point…"));
    emit pauseRequested();
  });
}
void JobWaitDialog::setActivity(const QString& value) {
  if (pause->isEnabled()) activity->setText(value.isEmpty() ? tr("Finishing jobs…") : value);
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
  filters->setCurrentRow(0);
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
        window->statusBar()->showMessage(tr("Scheduled backup started"), 5000);  // Hypothesis: notification duration.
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
      if (!done) window->warn(guiMessage(done.error()), done.error().message_id);
      window->readLibrary(true);
    });
  });
}
void JobCenter::join() {
  commands.waitForDone();
  queueWorker.waitForDone();
}
