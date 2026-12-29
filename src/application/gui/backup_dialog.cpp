#include "asset_model.hpp"
#include "backup_dialog.hpp"

#include "am/services/backup/preview.hpp"
#include "job_center.hpp"
#include "translations.hpp"
#include "window.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QDateTime>
#include <QTimeZone>
#include <QGroupBox>
#include <QSpinBox>
#include <limits>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QVBoxLayout>
#include <QStyle>

namespace {
QString sizeText(quint64 bytes) {
  return dataSizeText(double(bytes));
}
QLabel* note(QString text = {}) {
  auto* label = new QLabel(text);
  label->setTextFormat(Qt::PlainText);
  label->setWordWrap(true);
  return label;
}
}  // namespace

BackupDialog::BackupDialog(MainWindow* w) : QDialog(w), window(w) {
  setObjectName("backupDialog");
  setWindowTitle(tr("Back Up Library"));
  setAttribute(Qt::WA_DeleteOnClose);
  resize(600, 430);
  auto* layout = new QVBoxLayout(this);
  auto* scroll = new QScrollArea;
  scroll->setAccessibleName(windowTitle());
  scroll->setWidgetResizable(true);
  scroll->setFrameShape(QFrame::NoFrame);
  auto* body = new QWidget;
  scroll->setWidget(body);
  layout->addWidget(scroll);
  auto* form = new QVBoxLayout(body);
  auto* title = note(tr("Back Up Library"));
  auto font = title->font();
  font.setBold(true);
  font.setPointSizeF(font.pointSizeF() * 1.2);
  title->setFont(font);
  form->addWidget(title);
  auto* destination = new QLabel(tr("&Destination folder"));
  form->addWidget(destination);
  auto* path = new QHBoxLayout;
  form->addLayout(path);
  folder = new QLineEdit(QString::fromStdString(w->config.data.backup_folder));
  folder->setObjectName("backupFolder");
  destination->setBuddy(folder);
  path->addWidget(folder);
  auto* browse = new QPushButton(tr("&Browse…"));
  path->addWidget(browse);
  connect(browse, &QPushButton::clicked, this, [this] {
    auto selected = QFileDialog::getExistingDirectory(this, tr("Choose backup destination"), folder->text());
    if (!selected.isEmpty()) folder->setText(selected);
  });
  space = note();
  space->setObjectName("backupSpace");
  form->addWidget(space);
  trash = new QCheckBox(tr("Include &Trash"));
  trash->setObjectName("backupTrash");
  trash->setChecked(true);
  check = new QCheckBox(tr("&Check source assets while copying (slower)"));
  check->setObjectName("backupCheck");
  form->addWidget(trash);
  form->addWidget(check);
  scroll->setMinimumSize(check->sizeHint().width() + 6 * check->fontMetrics().height(),
                         3 * browse->sizeHint().height() + check->sizeHint().height() + trash->sizeHint().height());
  check->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
  trash->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
  form->addSpacing(style()->pixelMetric(QStyle::PM_LayoutVerticalSpacing));
  auto* group = new QGroupBox(tr("Schedule"));
  auto* schedule = new QVBoxLayout(group);
  auto* frequency = new QHBoxLayout;
  units = new QComboBox;
  units->setObjectName("backupUnits");
  units->setAccessibleName(tr("Backup frequency"));
  units->addItems({tr("Off"), tr("Every N hours"), tr("Every N days")});
  frequency->addWidget(units);
  interval = new QSpinBox;
  interval->setObjectName("backupInterval");
  interval->setAccessibleName(tr("Number of hours or days"));
  interval->setRange(1, (std::numeric_limits<int>::max)());
  frequency->addWidget(interval);
  saveSchedule = new QPushButton(tr("Save &Schedule"));
  saveSchedule->setObjectName("saveSchedule");
  frequency->addWidget(saveSchedule);
  schedule->addLayout(frequency);
  schedule->addWidget(note(tr("Runs only while this program is open")));
  delay = note(tr("A paused backup is holding up this schedule."));
  delay->setObjectName("backupDelayed");
  schedule->addWidget(delay);
  auto* controls = new QHBoxLayout;
  resume = new QPushButton(tr("Resume backup"));
  resume->setObjectName("resumeBackup");
  cancelJob = new QPushButton(tr("Cancel backup"));
  cancelJob->setObjectName("cancelBackup");
  controls->addWidget(resume);
  controls->addWidget(cancelJob);
  schedule->addLayout(controls);
  form->addWidget(group);
  if (const auto& s = w->jobsWindow->rows.schedule) {
    folder->setText(QString::fromStdString(s->to));
    trash->setChecked(s->include_trash);
    check->setChecked(s->verify_source);
    bool days = s->interval_seconds % 86400 == 0;
    units->setCurrentIndex(days ? 2 : 1);
    interval->setValue(static_cast<int>(std::min<std::int64_t>(interval->maximum(), s->interval_seconds / (days ? 86400 : 3600))));
  }
  connect(saveSchedule, &QPushButton::clicked, this, &BackupDialog::save);
  connect(units, &QComboBox::currentIndexChanged, this, &BackupDialog::refresh);
  connect(resume, &QPushButton::clicked, this, [this] { window->jobsWindow->control(paused, "resume"); });
  connect(cancelJob, &QPushButton::clicked, this, [this] { window->jobsWindow->control(paused, "cancel"); });
  history = note();
  history->setObjectName("backupHistory");
  form->addWidget(history);
  reason = note();
  form->addWidget(reason);
  form->addStretch();
  auto* buttons = new QDialogButtonBox(QDialogButtonBox::Cancel);
  layout->addWidget(buttons);
  start = buttons->addButton(tr("Back Up &Now"), QDialogButtonBox::AcceptRole);
  start->setDefault(true);
  start->setObjectName("backupNow");
  connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
  connect(start, &QPushButton::clicked, this, &BackupDialog::submit);
  debounce.setSingleShot(true);
  debounce.setInterval(200);  // Hypothesis: coalesce keystrokes before probing storage.
  connect(&debounce, &QTimer::timeout, this, &BackupDialog::validate);
  auto changed = [this] {
    ++revision;
    valid = false;
    space->setText(folder->text().isEmpty() ? tr("Choose a folder outside this library.") : tr("Checking destination…"));
    refresh();
    debounce.start();
  };
  connect(folder, &QLineEdit::textChanged, this, changed);
  connect(trash, &QCheckBox::toggled, this, changed);
  connect(w->jobsWindow, &JobCenter::activityChanged, this, &BackupDialog::refresh);
  changed();
  folder->setFocus();
}

void BackupDialog::validate() {
  if (folder->text().isEmpty() || !window->jobsWindow->writable()) return;
  if (!QDir::isAbsolutePath(folder->text())) {
    space->setText(tr("Enter an absolute folder path."));
    return;
  }
  am::backup::BackupOptions config;
  if (window->options.configureBackup) window->options.configureBackup(config);
  window->libraryWorker.start([w = window, config, self = QPointer(this), version = revision, root = window->libraryPath,
                               path = folder->text(), include = trash->isChecked()] {
    auto options = config;
    options.include_trash = include;
    auto result = am::backup::estimate(root.toStdU16String(), path.toStdU16String(), options);
    QMetaObject::invokeMethod(w, [self, version, result = std::move(result)] {
      if (!self || version != self->revision) return;
      self->valid = bool(result);
      QString text;
      if (!result) text = guiMessage(result.error());
      else {
        text = tr("About %1 needed · %2 free").arg(sizeText(result->needed), sizeText(result->available));
        if (result->needed > result->available) text += tr(" · Low space. The backup will check again.");
      }
      self->space->setText(text);
      self->refresh();
    });
  });
}

void BackupDialog::refresh() {
  auto* jobs = window->jobsWindow;
  using State = am::contracts::JobState;
  QString success, failure, error;
  paused.clear();
  const auto stamp = [](std::int64_t time) { return QDateTime::fromSecsSinceEpoch(time, QTimeZone::UTC).toString(Qt::ISODate); };
  if (const auto& s = jobs->rows.schedule) {
    if (s->last_success) success = stamp(*s->last_success);
    if (s->last_failure && s->last_error) {
      failure = stamp(*s->last_failure);
      error = *s->last_error == "cancelled" ? tr("Cancelled") : guiMessage(*s->last_error);
    }
  }
  for (const auto& row : std::as_const(jobs->rows.entries)) {
    if (row.job.type != "library.backup") continue;
    if (row.job.state == State::paused && row.params["scheduled"].toBool())
      paused = QString::fromStdString(row.job.job_id);
    auto when = QString::fromStdString(row.job.finished_at.value_or(row.job.created_at));
    if (row.job.state == State::succeeded && !row.attention && when > success) success = when;
    if (row.attention && when >= failure) {
      failure = when;
      error = row.backupResult;
      if (!row.warnings.isEmpty()) error += " · " + row.warnings.front();
      if (error.isEmpty()) error = tr("Failed");
    }
  }
  history->setToolTip((localTime(success, true) + "\n" + localTime(failure, true)).trimmed());
  history->setText(tr("Last successful backup   %1\nLast error   %2")
      .arg(success.isEmpty() ? tr("None") : localTime(success), failure.isEmpty() ? tr("None") : localTime(failure) + " · " + error));
  if (!jobs->writable()) {
    valid = false;
    space->clear();
  } else if (!valid && space->text().isEmpty() && !folder->text().isEmpty() && !debounce.isActive()) {
    debounce.start();
  }
  reason->setText(jobs->blocked);
  reason->setVisible(!jobs->blocked.isEmpty());
  const bool enabled = jobs->writable() && !jobs->pending;
  units->setEnabled(enabled);
  interval->setEnabled(enabled && units->currentIndex() != 0);
  saveSchedule->setEnabled(enabled && (valid || !units->currentIndex()));
  delay->setVisible(!paused.isEmpty());
  for (auto* button : {resume, cancelJob}) {
    button->setVisible(!paused.isEmpty());
    button->setEnabled(enabled);
  }
  start->setEnabled(valid && enabled);
}

void BackupDialog::submit() {
  auto* jobs = window->jobsWindow;
  if (!valid || !jobs->writable() || jobs->pending || window->finishing) return;
  const auto path = QDir::fromNativeSeparators(folder->text()).toStdString();
  am::contracts::JobSpec spec;
  spec.type = "library.backup";
  spec.params_json = am::backup::Json{{"to", path}, {"include_trash", trash->isChecked()},
                                      {"verify_source", check->isChecked()}, {"scheduled", false}}.dump();
  auto id = std::make_shared<QString>();
  jobs->dispatch([spec, id](app::WindowOwner& owner) -> am::Result<void> {
    auto ticket = owner.enqueue(spec);
    if (!ticket) return ticket.error();
    *id = QString::fromStdString(ticket->id);
    return {};
  }, [jobs, id] { jobs->openCenter(*id); });
  remember(path);
  accept();
}

void BackupDialog::save() {
  auto* jobs = window->jobsWindow;
  if (!jobs->writable() || jobs->pending || (!valid && units->currentIndex())) return;
  am::library::BackupSchedule settings;
  settings.interval_seconds = units->currentIndex() == 0 ? 0 :
      std::int64_t(interval->value()) * (units->currentIndex() == 1 ? 3600 : 86400);
  settings.to = QDir::fromNativeSeparators(folder->text()).toStdString();
  settings.include_trash = trash->isChecked();
  settings.verify_source = check->isChecked();
  jobs->dispatch([settings](app::WindowOwner& owner) {
    return owner.write([&](am::catalog::Catalog& catalog) {
      auto* state = catalog.library().database(am::library::DatabaseKind::state);
      return settings.interval_seconds ? am::library::set_backup_schedule(state, settings)
                                       : am::library::clear_backup_schedule(state);
    });
  }, [jobs, settings] {
    if (settings.interval_seconds) jobs->rows.schedule = settings;
    else jobs->rows.schedule.reset();
    jobs->pollBackup();
  });
  if (settings.interval_seconds) remember(settings.to);
  accept();
}

void BackupDialog::remember(const std::string& path) {
  if (window->config.canSave(File::ui)) {
    window->config.data.backup_folder = path;
    window->save(File::ui);
  }
}
