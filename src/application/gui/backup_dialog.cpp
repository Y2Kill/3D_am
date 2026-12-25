#include "backup_dialog.hpp"

#include "am/services/backup/preview.hpp"
#include "job_center.hpp"
#include "translations.hpp"
#include "window.hpp"

#include <QCheckBox>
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
  return QLocale().formattedDataSize(static_cast<qint64>(bytes), 1, QLocale::DataSizeSIFormat);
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
  scroll->setWidgetResizable(true);
  scroll->setFrameShape(QFrame::NoFrame);
  auto* body = new QWidget;
  scroll->setWidget(body);
  layout->addWidget(scroll);
  auto* form = new QVBoxLayout(body);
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
  form->addSpacing(style()->pixelMetric(QStyle::PM_LayoutVerticalSpacing));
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
  window->libraryWorker.start([w = window, self = QPointer(this), version = revision, root = window->libraryPath,
                               path = folder->text(), include = trash->isChecked()] {
    am::backup::BackupOptions options;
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
  for (const auto& row : std::as_const(jobs->rows.entries)) {
    if (row.job.type != "library.backup") continue;
    auto when = QString::fromStdString(row.job.finished_at.value_or(row.job.created_at));
    if (row.job.state == State::succeeded && !row.attention && when > success) success = when;
    if (row.attention && when > failure) {
      failure = when;
      error = row.warnings.value(0, tr("Failed"));
    }
  }
  history->setText(tr("Last successful backup   %1\nLast error   %2")
      .arg(success.isEmpty() ? tr("None") : success, failure.isEmpty() ? tr("None") : failure + " · " + error));
  reason->setText(jobs->blocked);
  reason->setVisible(!jobs->blocked.isEmpty());
  start->setEnabled(valid && jobs->writable() && !jobs->pending);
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
  if (window->config.canSave(File::ui)) {
    window->config.data.backup_folder = path;
    window->save(File::ui);
  }
  accept();
}
