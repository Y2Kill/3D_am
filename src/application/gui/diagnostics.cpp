#include "window.hpp"
#include "separate_window.hpp"
#include "translations.hpp"
#include "am/application/logging.hpp"
#include "am/foundation/version.hpp"

#include <QApplication>
#include <QClipboard>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QSysInfo>
#include <QTime>
#include <QVBoxLayout>

using am::log::Level;

void MainWindow::configureLog() {
  if (options.noLog || (options.logDir.isEmpty() && !config.data.logging_enabled)) {
    am::log::set_sink(nullptr);
    fileLog.reset();
    return;
  }
  app::LoggingOptions settings;
  settings.directory = logDirectory.toStdU16String();
  settings.level = config.data.logging_detailed ? Level::debug : Level::info;
  for (auto level : {Level::trace, Level::debug, Level::info, Level::warning, Level::error, Level::critical})
    if (am::log::level_name(level) == options.logLevel.toStdString()) settings.level = level;
  const bool starting = !fileLog;
  auto opened = app::open_file_log(settings);
  if (!opened) {
    warn(guiMessage(opened.error()), opened.error().message_id);
    return;
  }
  fileLog = *opened;
  if (starting) {
    AM_LOG(info, "gui", "app.start", "GUI started",
           {{"version", std::string(am::kAppVersion)}, {"os", QSysInfo::productType().toStdString()},
            {"arch", QSysInfo::currentCpuArchitecture().toStdString()},
            {"mode", std::string(options.safe ? "safe" : "normal")}});
  }
}

void MainWindow::logLibraryClose() {
  if (!hasLibrary()) return;
  AM_LOG(info, "gui", "library.close", "Library closed",
         {{"library_id", libraryId.toStdString()}, {"assets", libraryAssets}});
}

void MainWindow::recordMessage(const QString& text, Level level, const std::string& id) {
  if (text.isEmpty()) return;
  const auto label = QString::fromStdString(std::string(am::log::level_name(level)));
  const auto line = QTime::currentTime().toString("HH:mm:ss") + "  " + label + "  " + text;
  messages.append(line);
  if (messages.size() > 500) messages.removeFirst();
  if (historyList) {
    historyList->addItem(line);
    if (historyList->count() > 500) delete historyList->takeItem(0);
    if (historyDialog->isVisible() && !historyScroll.isActive()) historyScroll.start(0);
  }
  // Hide the entire translated value on export. Name redaction keeps a suffix
  // after the last dot, which is unsafe for free-form text.
  if (am::log::enabled(level))
    am::log::write(level, "gui", id == "am.gui.translation_failed" ? "translation.failed" : "gui.message",
                   "Window message", {{"message_id", id}, {"text", text.toStdString(), am::log::FieldKind::path}});
}

void MainWindow::setStatus(QLabel* label, const QString& text) {
  if (label->text() != text) recordMessage(text);
  label->setText(text);
}

void MainWindow::showHistory() {
  if (!historyDialog) {
    historyDialog = new QDialog(this);
    historyDialog->setObjectName("messageHistory");
    historyDialog->setWindowTitle(tr("Message History"));
    historyDialog->resize(640, 360);
    auto* layout = new QVBoxLayout(historyDialog);
    historyList = new QListWidget;
    historyList->setAccessibleName(historyDialog->windowTitle());
    historyList->addItems(messages);
    historyScroll.setSingleShot(true);
    connect(&historyScroll, &QTimer::timeout, historyList, &QListWidget::scrollToBottom);
    historyList->setSelectionMode(QAbstractItemView::ExtendedSelection);
    layout->addWidget(historyList);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close);
    auto* copy = buttons->addButton(tr("Copy"), QDialogButtonBox::ActionRole);
    copy->setObjectName("copyMessages");
    connect(copy, &QPushButton::clicked, this, [this] {
      QStringList selection;
      for (int i = 0; i < historyList->count(); ++i)
        if (historyList->item(i)->isSelected()) selection.append(historyList->item(i)->text());
      QApplication::clipboard()->setText((selection.isEmpty() ? messages : selection).join('\n'));
    });
    connect(buttons, &QDialogButtonBox::rejected, historyDialog, &QDialog::reject);
    layout->addWidget(buttons);
  }
  bringForward(historyDialog);
  historyList->scrollToBottom();
}

void MainWindow::exportDiagnostics() {
  if (exportDialog) {
    bringForward(exportDialog);
    return;
  }
  auto* dialog = exportDialog = new QDialog(this);
  dialog->setWindowTitle(tr("Export Diagnostics"));
  dialog->setObjectName("exportDiagnostics");
  dialog->resize(520, 220);
  auto* layout = new QVBoxLayout(dialog);
  // QLabel's default minimum only reserves one line. Recalculate the
  // wrapped height when the dialog narrows or uses a larger system font.
  class Explanation final : public QLabel {
   public:
    using QLabel::QLabel;
    void resizeEvent(QResizeEvent* event) override {
      QLabel::resizeEvent(event);
      setMinimumHeight(fontMetrics().boundingRect(rect(), Qt::TextWordWrap, text()).height());
    }
  };
  auto* explanation = new Explanation(tr("Save system information, local logs and a library summary in a ZIP. "
                                         "IDs, times and system details remain. Review the ZIP before sharing it. "
                                         "Anyone can see attachments to a public issue. Nothing is sent automatically."));
  explanation->setWordWrap(true);
  layout->addWidget(explanation);
  auto* row = new QHBoxLayout;
  auto* path = new QLineEdit;
  path->setObjectName("diagnosticPath");
  path->setPlaceholderText(tr("Full path to a new ZIP file"));
  path->setAccessibleName(path->placeholderText());
  row->addWidget(path);
  auto* browse = new QPushButton(tr("Browse…"));
  row->addWidget(browse);
  layout->addLayout(row);
  connect(browse, &QPushButton::clicked, dialog, [dialog, path] {
    const auto file = QFileDialog::getSaveFileName(dialog, tr("Export Diagnostics"), path->text(),
                                                    tr("ZIP files (*.zip)"), nullptr, QFileDialog::DontConfirmOverwrite);
    if (!file.isEmpty()) path->setText(file.endsWith(".zip", Qt::CaseInsensitive) ? file : file + ".zip");
  });
  auto* status = new QLabel;
  status->setObjectName("diagnosticResult");
  status->setTextFormat(Qt::PlainText);
  status->setWordWrap(true);
  status->setTextInteractionFlags(Qt::TextSelectableByMouse);
  layout->addWidget(status, 1);
  auto* buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel);
  auto* saveButton = buttons->button(QDialogButtonBox::Save);
  saveButton->setEnabled(false);
  layout->addWidget(buttons);
  connect(path, &QLineEdit::textChanged, dialog, [saveButton](const QString& value) {
    saveButton->setEnabled(QDir::isAbsolutePath(value) && value.endsWith(".zip", Qt::CaseInsensitive));
  });
  connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
  connect(buttons, &QDialogButtonBox::accepted, dialog, [=, this] {
    app::DiagnosticOptions request;
    request.output = path->text().toStdU16String();
    if (hasLibrary()) request.library = libraryPath.toStdU16String();
    path->setEnabled(false);
    browse->setEnabled(false);
    saveButton->setEnabled(false);
    buttons->button(QDialogButtonBox::Cancel)->setText(tr("Close"));
    status->setText(tr("Exporting…"));
    diagnosticWorker.start([=, this, directory = logDirectory, sink = fileLog]() mutable {
      app::flush_file_log(sink);
      if (!directory.isEmpty() && QDir(directory).exists()) request.log_directory = directory.toStdU16String();
      auto result = app::export_diagnostics(request);
      QMetaObject::invokeMethod(this, [=, this, result = std::move(result)] {
        path->setEnabled(true);
        browse->setEnabled(true);
        saveButton->setEnabled(true);
        if (!result) {
          status->setText(guiMessage(result.error()));
          recordMessage(status->text(), Level::error, result.error().message_id);
          return;
        }
        auto summary = tr("ZIP saved. Replaced %1 paths, %2 names, %3 users and %4 hosts.")
                           .arg(result->path_replacements).arg(result->name_replacements)
                           .arg(result->user_replacements).arg(result->host_replacements);
        if (!result->logs_available) summary += "\n" + tr("Logs unavailable.");
        for (const auto& source : result->unavailable)
          summary += "\n" + tr("Unavailable %1 — %2 (%3)").arg(QString::fromStdString(source.source_kind),
                       QString::fromStdString(source.name), QString::fromStdString(source.reason));
        for (const auto& issue : result->warnings) {
          summary += "\n" + guiMessage(issue);
          warn(guiMessage(issue), issue.message_id);
        }
        status->setText(summary);
        recordMessage(summary);
      });
    });
  });
  dialog->show();
}
