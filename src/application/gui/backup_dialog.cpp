#include "asset_model.hpp"
#include "backup_dialog.hpp"

#include "am/services/backup/preview.hpp"
#include "job_center.hpp"
#include "translations.hpp"
#include "window.hpp"
#include "window_rules.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QDateTime>
#include <QTimeZone>
#include <QSpinBox>
#include <limits>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QResizeEvent>
#include <QFrame>
#include <QVBoxLayout>
#include <QStyle>

namespace {
QString sizeText(quint64 bytes) {
  return dataSizeText(double(bytes));
}
// An asynchronous validation message can wrap after the dialog was sized.
class BackupNote final : public QLabel {
 public:
  using QLabel::QLabel;
  QSize minimumSizeHint() const override {
    auto hint = QLabel::minimumSizeHint();
    if (width() > 0) hint.setHeight(std::max(hint.height(), heightForWidth(width())));
    return hint;
  }
 protected:
  void resizeEvent(QResizeEvent* event) override {
    QLabel::resizeEvent(event);
    if (event->oldSize().width() != width()) updateGeometry();
  }
};
QLabel* note(QString text = {}) {
  auto* label = new BackupNote(text);
  label->setTextFormat(Qt::PlainText);
  label->setWordWrap(true);
  return label;
}
}  // namespace

BackupDialog::BackupDialog(MainWindow* w) : QDialog(w), window(w) {
  setObjectName("backupDialog");
  setWindowTitle(tr("Back Up Library"));
  setAttribute(Qt::WA_DeleteOnClose);
  auto* layout = new QVBoxLayout(this);
  rules::applySpacing(layout);
  auto* form = layout;
  auto* banner = new QFrame;
  banner->setFrameShape(QFrame::StyledPanel);
  auto* summary = new QVBoxLayout(banner);
  rules::applySpacing(summary, rules::gap);
  history = note();
  history->setObjectName("backupHistory");
  auto font = history->font();
  font.setBold(true);
  history->setFont(font);
  summary->addWidget(history);
  lastProblem = note();
  lastProblem->setObjectName("backupProblem");
  auto* problemLine = new QHBoxLayout;
  auto* warning = new QLabel;
  warning->setPixmap(style()->standardIcon(QStyle::SP_MessageBoxWarning).pixmap(style()->pixelMetric(QStyle::PM_SmallIconSize)));
  warning->setObjectName("backupWarning");
  problemLine->addWidget(warning);
  problemLine->addWidget(lastProblem, 1);
  summary->addLayout(problemLine);
  form->addWidget(banner);
  auto* destination = new QLabel(tr("&Folder"));
  auto* path = new QHBoxLayout;
  form->addLayout(path);
  folder = new QLineEdit(QString::fromStdString(w->config.data.backup_folder));
  folder->setObjectName("backupFolder");
  destination->setBuddy(folder);
  rules::displayPath(folder);
  path->addWidget(destination);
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
  check = new QCheckBox(tr("&Check assets for damage while copying (slower)"));
  check->setObjectName("backupCheck");
  form->addWidget(trash);
  form->addWidget(check);
  auto* divider = new QFrame;
  divider->setFrameShape(QFrame::HLine);
  form->addWidget(divider);
  auto* frequency = new QHBoxLayout;
  automatic = new QCheckBox(tr("Back up &automatically every"));
  automatic->setObjectName("backupAutomatic");
  frequency->addWidget(automatic);
  units = new QComboBox;
  units->setObjectName("backupUnits");
  units->setAccessibleName(tr("Backup frequency"));
  units->addItem(tr("hour"), 3600);
  units->addItem(tr("day"), 86400);
  interval = new QSpinBox;
  interval->setObjectName("backupInterval");
  interval->setAccessibleName(tr("Number of hours or days"));
  interval->setRange(1, (std::numeric_limits<int>::max)());
  interval->setFixedWidth(interval->sizeHint().width());
  frequency->addWidget(interval);
  frequency->addWidget(units);
  frequency->addStretch();
  saveSchedule = new QPushButton(tr("Save &Schedule"));
  saveSchedule->setObjectName("saveSchedule");
  frequency->addWidget(saveSchedule);
  form->addLayout(frequency);
  scheduleHint = note();
  scheduleHint->setObjectName("scheduleHint");
  form->addWidget(scheduleHint);
  auto* box = new QFrame;
  held = box;
  box->setFrameShape(QFrame::StyledPanel);
  auto* schedule = new QVBoxLayout(box);
  rules::applySpacing(schedule, rules::gap);
  delay = note(tr("A paused backup is holding up this schedule."));
  delay->setObjectName("backupDelayed");
  schedule->addWidget(delay);
  auto* controls = new QHBoxLayout;
  resume = new QPushButton(tr("Resume Backup"));
  resume->setObjectName("resumeBackup");
  cancelJob = new QPushButton(tr("Cancel Backup"));
  cancelJob->setObjectName("cancelBackup");
  controls->addWidget(resume);
  controls->addWidget(cancelJob);
  schedule->addLayout(controls);
  controls->addStretch();
  form->addWidget(held);
  if (const auto& s = w->jobsWindow->rows.schedule) {
    folder->setText(QString::fromStdString(s->to));
    trash->setChecked(s->include_trash);
    check->setChecked(s->verify_source);
    automatic->setChecked(true);
    const auto value = s->interval_seconds;
    const bool days = value % 86400 == 0;
    const auto n = value / (days ? 86400 : 3600);
    if (value % 3600 || n > interval->maximum()) {
      QStringList parts;
      auto add = [&](qint64 count, QString one, QString many) {
        if (count) parts << (count == 1 ? one : many).arg(count);
      };
      add(value / 3600, tr("%1 hour"), tr("%1 hours"));
      add(value / 60 % 60, tr("%1 minute"), tr("%1 minutes"));
      add(value % 60, tr("%1 second"), tr("%1 seconds"));
      units->addItem(parts.join(" "), QVariant::fromValue<qint64>(value));
      units->setCurrentIndex(2);
    } else {
      units->setCurrentIndex(days ? 1 : 0);
      interval->setValue(static_cast<int>(n));
    }
  }
  connect(automatic, &QCheckBox::toggled, this, &BackupDialog::refresh);
  connect(interval, &QSpinBox::valueChanged, this, &BackupDialog::refresh);
  connect(check, &QCheckBox::toggled, this, &BackupDialog::refresh);
  connect(saveSchedule, &QPushButton::clicked, this, &BackupDialog::save);
  connect(units, &QComboBox::currentIndexChanged, this, &BackupDialog::refresh);
  connect(resume, &QPushButton::clicked, this, [this] { window->jobsWindow->control(paused, "resume"); });
  connect(cancelJob, &QPushButton::clicked, this, [this] { window->jobsWindow->control(paused, "cancel"); });
  reason = note();
  form->addWidget(reason);
  form->addStretch();
  auto* footer = new QHBoxLayout;
  layout->addLayout(footer);
  unsaved = note(tr("Schedule not saved"));
  unsaved->setObjectName("scheduleUnsaved");
  footer->addWidget(unsaved, 1);
  auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close);
  footer->addWidget(buttons);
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
  rules::sizeToContents(*this);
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

std::int64_t BackupDialog::seconds() const {
  if (!automatic->isChecked()) return 0;
  const auto unit = units->currentData().toLongLong();
  return units->currentIndex() == 2 ? unit : unit * interval->value();
}

void BackupDialog::refresh() {
  auto* jobs = window->jobsWindow;
  using State = am::contracts::JobState;
  QString success, failure, error, outcome;
  bool attempted = false;
  paused.clear();
  const auto stamp = [](std::int64_t time) { return QDateTime::fromSecsSinceEpoch(time, QTimeZone::UTC).toString(Qt::ISODate); };
  const auto date = [](const QString& value) { return QDateTime::fromString(value, Qt::ISODateWithMs); };
  if (const auto& s = jobs->rows.schedule) {
    if (s->last_success) success = stamp(*s->last_success);
    if (s->last_failure && s->last_error) {
      failure = stamp(*s->last_failure);
      error = *s->last_error == "cancelled" ? tr("Cancelled") : guiMessage(*s->last_error);
    }
  }
  for (const auto& row : std::as_const(jobs->rows.entries)) {
    if (row.job.type != "library.backup") continue;
    attempted = true;
    if (row.job.state == State::paused && row.params["scheduled"].toBool())
      paused = QString::fromStdString(row.job.job_id);
    if (!job_finished(row.job.state)) continue;
    const auto when = QString::fromStdString(row.job.finished_at.value_or(row.job.created_at));
    if (row.job.state == State::succeeded && !row.attention && date(when) >= date(success)) {
      success = when;
      outcome = row.backupResult;
      if (row.result["assets"].isDouble()) {
        const auto count = row.result["assets"].toInteger();
        outcome += (count == 1 ? tr(" · %1 asset") : tr(" · %1 assets")).arg(count);
      }
    }
    if ((row.attention || row.job.state == State::cancelled) && date(when) >= date(failure)) {
      failure = when;
      error = row.job.state == State::cancelled ? tr("Cancelled") : row.backupResult;
      if (!row.warnings.isEmpty()) error += " · " + row.warnings.front();
      if (error.isEmpty()) error = tr("Failed");
    }
  }
  history->setToolTip(localTime(success, true));
  history->setText(success.isEmpty() ? (attempted || !failure.isEmpty() ? tr("No successful backups yet") : tr("No backups yet"))
      : tr("Last backup: %1").arg(localTime(success)) + (outcome.isEmpty() ? QString{} : "\n" + outcome));
  const bool newer = date(failure) > date(success);
  lastProblem->setVisible(newer);
  findChild<QLabel*>("backupWarning")->setVisible(newer);
  lastProblem->setToolTip(localTime(failure, true));
  lastProblem->setText(tr("%1 · %2").arg(localTime(failure), error));
  if (!jobs->writable()) {
    valid = false;
    space->clear();
  } else if (!valid && space->text().isEmpty() && !folder->text().isEmpty() && !debounce.isActive()) {
    debounce.start();
  }
  reason->setText(jobs->blocked);
  reason->setVisible(!jobs->blocked.isEmpty());
  const bool enabled = jobs->writable() && !jobs->pending;
  const auto& saved = jobs->rows.schedule;
  const auto value = seconds();
  const bool changed = saved ? value != saved->interval_seconds ||
      QDir::fromNativeSeparators(folder->text()) != QDir::fromNativeSeparators(QString::fromStdString(saved->to)) ||
      trash->isChecked() != saved->include_trash || check->isChecked() != saved->verify_source : value != 0;
  automatic->setEnabled(enabled);
  units->setEnabled(enabled && value);
  interval->setVisible(units->currentIndex() != 2);
  interval->setEnabled(enabled && value);
  units->setItemText(0, interval->value() == 1 ? tr("hour") : tr("hours"));
  units->setItemText(1, interval->value() == 1 ? tr("day") : tr("days"));
  saveSchedule->setEnabled(enabled && changed && (valid || !value));
  unsaved->setVisible(changed);
  QString hint = tr("Uses the folder and options above. Runs only while the program is open.");
  if (value && paused.isEmpty()) {
    if (changed) hint += tr(" Due when saved.");
    else if (saved) {
      const auto anchor = std::max(saved->last_run.value_or(0), saved->last_success.value_or(0));
      if (saved->last_outcome == "running" || saved->last_outcome == "queued") hint += tr(" Scheduled backup in progress.");
      else if (!saved->last_run || anchor <= QDateTime::currentSecsSinceEpoch() - value)
        hint += tr(" Due at the next check.");
      else if (anchor <= (std::numeric_limits<qint64>::max)() / 1000 - value)
        hint += tr(" Next: %1").arg(localTime(stamp(anchor + value)));
    }
  }
  scheduleHint->setText(hint);
  held->setVisible(!paused.isEmpty());
  delay->setText(saved ? tr("A paused backup is holding up this schedule.") : tr("A scheduled backup is paused."));
  for (auto* button : {resume, cancelJob}) {
    button->setVisible(!paused.isEmpty());
    button->setEnabled(enabled);
  }
  start->setEnabled(valid && enabled);
  start->setToolTip(start->isEnabled() ? QString() : enabled ? space->text() : jobs->blocked);
  saveSchedule->setToolTip(saveSchedule->isEnabled() ? QString() :
      !changed ? tr("The schedule has not changed.") : start->toolTip());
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
  if (!jobs->writable() || jobs->pending || (!valid && seconds())) return;
  am::library::BackupSchedule settings;
  settings.interval_seconds = seconds();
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
