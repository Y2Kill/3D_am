#include "icons.hpp"
#include "window.hpp"
#include "window_rules.hpp"
#include "asset_model.hpp"
#include "separate_window.hpp"
#include "translations.hpp"
#include "am/application/logging.hpp"
#include "am/foundation/version.hpp"

#include <algorithm>
#include <mutex>
#include <QAbstractListModel>
#include <QCheckBox>
#include <QComboBox>
#include <QDateTime>
#include <QKeyEvent>
#include <QDesktopServices>
#include <QFontDatabase>
#include <QPainter>
#include <QPlainTextEdit>
#include <QScrollBar>
#include <QShortcut>
#include <QSplitter>
#include <QStyle>
#include <QStyledItemDelegate>
#include <QToolTip>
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

namespace {
class MessageColumns final : public QStyledItemDelegate {
 public:
  using QStyledItemDelegate::QStyledItemDelegate;
  void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override {
    QStyleOptionViewItem cell(option);
    initStyleOption(&cell, index);
    const auto text = cell.text;
    const auto level = text.section("  ", 1, 1);
    cell.text.clear();
    auto* style = cell.widget->style();
    style->drawControl(QStyle::CE_ItemViewItem, &cell, painter, cell.widget);
    const bool selected = cell.state & QStyle::State_Selected;
    const auto icon = level == "warning" ? icons::get(icons::Name::TriangleAlert) :
        level == "error" || level == "critical" ? icons::get(icons::Name::CircleX) : QIcon();
    auto rect = option.rect.adjusted(4, 0, -4, 0);
    const auto time = text.section("  ", 0, 0);
    const int side = option.fontMetrics.height();
    painter->save();
    painter->setPen(cell.palette.color(cell.state & QStyle::State_Selected ? QPalette::HighlightedText : QPalette::Text));
    int levelWidth = 0;
    for (auto name : {"debug", "warning", "critical"})
      levelWidth = qMax(levelWidth, option.fontMetrics.horizontalAdvance(QLatin1String(name)));
    painter->drawText(rect, Qt::AlignVCenter, level);
    rect.setLeft(rect.left() + levelWidth + rules::gap);
    painter->drawText(rect, Qt::AlignVCenter, time);
    rect.setLeft(rect.left() + option.fontMetrics.horizontalAdvance("88:88:88") + rules::gap);
    icon.paint(painter, QRect(rect.left(), rect.top(), side, rect.height()), Qt::AlignCenter,
               selected && cell.palette.highlightedText() != cell.palette.text() ? QIcon::Selected : QIcon::Normal);
    rect.setLeft(rect.left() + side + rules::gap);
    painter->drawText(rect, Qt::AlignVCenter, option.fontMetrics.elidedText(
        text.section("  ", 2).replace('\n', ' '), Qt::ElideRight, rect.width()));
    painter->restore();
  }
};
}  // namespace

void MainWindow::recordMessage(const QString& text, Level level, const std::string& id) {
  if (text.isEmpty()) return;
  const auto label = QString::fromStdString(std::string(am::log::level_name(level)));
  const auto line = QTime::currentTime().toString("HH:mm:ss") + "  " + label + "  " + text;
  messages.prepend(line);
  if (messages.size() > 500) messages.removeLast();
  if (historyList) {
    auto* bar = historyList->verticalScrollBar();
    auto* anchor = bar->value() ? historyList->itemAt(2, 2) : nullptr;
    historyList->insertItem(0, line);
    historyList->item(0)->setToolTip(line);
    if (historyList->count() > 500) {
      if (anchor == historyList->item(500)) anchor = historyList->item(499);
      delete historyList->takeItem(500);
    }
    historyList->findChild<QLabel*>("emptyHistory")->hide();
    historyDialog->findChild<QPushButton*>("copyMessages")->setEnabled(true);
    if (anchor) historyList->scrollToItem(anchor, QAbstractItemView::PositionAtTop);
    else historyList->scrollToTop();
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
    for (int i = 0; i < historyList->count(); ++i) historyList->item(i)->setToolTip(messages[i]);
    historyList->setMinimumWidth(rules::questionWidth - 2 * rules::margin);
    historyList->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    historyList->setVerticalScrollMode(QAbstractItemView::ScrollPerItem);
    historyList->setItemDelegate(new MessageColumns(historyList));
    auto* empty = rules::emptyHint(historyList->viewport(), tr("No messages in this session."));
    empty->setObjectName("emptyHistory");
    empty->setVisible(messages.isEmpty());
    historyList->setSelectionMode(QAbstractItemView::ExtendedSelection);
    layout->addWidget(historyList);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close);
    auto* copy = buttons->addButton(tr("Copy"), QDialogButtonBox::ActionRole);
    copy->setObjectName("copyMessages");
    copy->setEnabled(!messages.isEmpty());
    rules::applySpacing(layout);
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
  historyList->scrollToTop();
}

namespace {
// Some styles draw the same combo box before and after a keyboard focus change.
class PeriodBox final : public QComboBox {
  void paintEvent(QPaintEvent* event) override {
    QComboBox::paintEvent(event);
    if (hasFocus() && rules::showFocus()) {
      QPainter painter(this);
      painter.setPen(QPen(palette().buttonText(), 2));
      painter.drawRect(rect().adjusted(1, 1, -1, -1));
    }
  }
};

// QLineEdit normally propagates Enter to the dialog's default Save button.
class SearchField final : public QLineEdit {
  void keyPressEvent(QKeyEvent* event) override {
    if (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) {
      event->accept();
      emit returnPressed();
      return;
    }
    QLineEdit::keyPressEvent(event);
  }
};

// The package owns all text. Rows only index the selected file, including
// its original line endings for copying and exact byte comparisons.
class PreviewLines final : public QAbstractListModel {
 public:
  using QAbstractListModel::QAbstractListModel;
  app::DiagnosticPreview package;
  std::string_view text;
  std::vector<std::size_t> offsets;
  std::size_t match = std::string_view::npos;
  std::size_t length = 0;
  int columns = 0;

  void select(app::DiagnosticPreview value = {}, const std::string& name = {}) {
    beginResetModel();
    text = {};
    package = std::move(value);
    if (package) text = package->files.at(name);
    match = std::string_view::npos;
    columns = 0;
    offsets.clear();
    for (std::size_t pos = 0; pos < text.size();) {
      offsets.push_back(pos);
      const auto end = text.find('\n', pos);
      pos = end == text.npos ? text.size() : end + 1;
      columns = std::max(columns, static_cast<int>(pos - offsets.back()));
    }
    if (!package) std::vector<std::size_t>().swap(offsets);
    endResetModel();
  }
  int rowCount(const QModelIndex& parent = {}) const override {
    return parent.isValid() ? 0 : static_cast<int>(offsets.size());
  }
  std::string_view line(int row) const {
    const auto start = offsets[row];
    const auto end = row + 1 == rowCount() ? text.size() : offsets[row + 1];
    return text.substr(start, end - start);
  }
  QVariant data(const QModelIndex& index, int role) const override {
    if (!index.isValid() || role != Qt::DisplayRole) return {};
    auto bytes = line(index.row());
    if (bytes.ends_with('\n')) bytes.remove_suffix(1);
    return QString::fromUtf8(bytes.data(), static_cast<qsizetype>(bytes.size()));
  }
};

class LineDelegate final : public QStyledItemDelegate {
 public:
  explicit LineDelegate(QListView* view, PreviewLines* source) : QStyledItemDelegate(view), lines(source) {}
  QSize sizeHint(const QStyleOptionViewItem& option, const QModelIndex&) const override {
    const auto width = 12 + qint64(lines->columns) * option.fontMetrics.horizontalAdvance('M');
    return {int(std::min<qint64>(QWIDGETSIZE_MAX, width)), option.fontMetrics.height() + 4};
  }
  void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override {
    // Avoid shaping a whole multi-hundred-KB line for every scroll event.
    const auto& rect = option.rect;
    const auto cell = std::max(1, option.fontMetrics.horizontalAdvance('M'));
    const int skip = std::max(0, -rect.left() / cell - 1);
    const int count = option.widget->width() / cell + 4;
    auto bytes = lines->line(index.row());
    if (bytes.ends_with('\n')) bytes.remove_suffix(1);
    const auto start = lines->offsets[index.row()];
    const bool hit = lines->match >= start && lines->match < start + bytes.size();
    const bool ascii = std::all_of(bytes.begin(), bytes.end(), [](unsigned char c) { return c < 128; });
    const auto visible = ascii ? QString::fromLatin1(QByteArrayView(bytes.data(), qsizetype(bytes.size())).mid(skip, count))
                               : QString::fromUtf8(bytes.data(), qsizetype(bytes.size())).mid(skip, count);
    const bool selected = option.state.testFlag(QStyle::State_Selected);
    const auto& colors = option.palette;
    painter->save();
    painter->setFont(option.font);
    if (selected) painter->fillRect(rect, colors.highlight());
    painter->setPen(selected ? colors.highlightedText().color() : colors.text().color());
    const int x = rect.left() + 5 + skip * cell;
    const int y = rect.top() + 2 + option.fontMetrics.ascent();
    painter->drawText(x, y, visible);
    if (hit) {
      const int first = static_cast<int>(QString::fromUtf8(bytes.data(), qsizetype(lines->match - start)).size()) - skip;
      const int last = first + int(QString::fromUtf8(lines->text.data() + lines->match, qsizetype(lines->length)).size());
      if (last > 0 && first < count) {
        const int left = x + option.fontMetrics.horizontalAdvance(visible.left(std::max(0, first)));
        const int right = x + option.fontMetrics.horizontalAdvance(visible.left(last));
        painter->drawLine(left, y + 1, right, y + 1);
        painter->drawLine(left, y + 2, right, y + 2);
      }
    }
    if (option.state.testFlag(QStyle::State_HasFocus) && rules::showFocus())
      rules::drawFocus(painter, {0, rect.top(), option.widget->width() - 2, rect.height() - 1}, colors.accent().color());
    painter->restore();
  }
 private:
  PreviewLines* lines;
};

struct PreviewState {
  std::stop_source preparation, search;
  app::DiagnosticPreview package;
  QString library, id, saved, shown;
  bool saving = false, stale = false;
};
}  // namespace

void MainWindow::exportDiagnostics() {
  if (exportDialog) {
    bringForward(exportDialog);
    return;
  }
  auto* dialog = exportDialog = new QDialog(this);
  dialog->setWindowTitle(tr("Export Diagnostics"));
  dialog->setObjectName("exportDiagnostics");
  dialog->resize(900, 590);
  auto* layout = new QVBoxLayout(dialog);
  auto note = [&](const QString& text) {
    auto* label = new QLabel(text);
    label->setTextFormat(Qt::PlainText);
    label->setWordWrap(true);
    layout->addWidget(label);
    return label;
  };
  rules::applySpacing(layout);
  auto* choices = new QHBoxLayout;
  auto* period = new PeriodBox;
  period->setObjectName("diagnosticPeriod");
  period->addItems({tr("None"), tr("Last 24 hours"), tr("Last 7 days"), tr("All")});
  period->setCurrentIndex(2);
  auto* caption = new QLabel(tr("Logs from"));
  caption->setBuddy(period);
  period->setAccessibleName(caption->text());
  auto* library = new QCheckBox(tr("Library summary and recent operations"));
  library->setObjectName("diagnosticLibrary");
  library->setChecked(hasLibrary());
  library->setEnabled(hasLibrary());
  auto* refresh = new QPushButton(tr("Refresh"));
  refresh->setObjectName("diagnosticRefresh");
  choices->addWidget(caption);
  choices->addWidget(period);
  choices->addWidget(library);
  choices->addStretch();
  choices->addWidget(refresh);
  layout->addLayout(choices);
  auto* status = note({});
  status->setObjectName("diagnosticResult");
  status->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
  auto* split = new QSplitter;
  auto* files = new QListWidget;
  files->setObjectName("diagnosticFiles");
  files->setAccessibleName(tr("Files in the ZIP"));
  files->setTextElideMode(Qt::ElideMiddle);
  files->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  split->addWidget(files);
  auto* pane = new QWidget;
  auto* right = new QVBoxLayout(pane);
  right->setContentsMargins(0, 0, 0, 0);
  auto* bar = new QHBoxLayout;
  auto* find = new SearchField;
  find->setObjectName("diagnosticFind");
  find->setPlaceholderText(tr("Find in this file"));
  find->setAccessibleName(find->placeholderText());
  auto* next = new QPushButton(tr("Next"));
  next->setObjectName("diagnosticNext");
  auto* copy = new QPushButton(tr("Copy"));
  copy->setObjectName("diagnosticCopy");
  bar->addWidget(find);
  bar->addWidget(next);
  bar->addWidget(copy);
  right->addLayout(bar);
  auto* view = new QListView;
  view->setObjectName("diagnosticText");
  view->setAccessibleName(tr("File contents"));
  auto mono = QFontDatabase::systemFont(QFontDatabase::FixedFont);
#ifdef Q_OS_WIN
  mono.setFamily("Consolas");
#endif
  mono.setStyleHint(QFont::Monospace);
  mono.setPointSizeF(dialog->font().pointSizeF());
  view->setFont(mono);
  view->setSelectionMode(QAbstractItemView::ExtendedSelection);
  view->setEditTriggers(QAbstractItemView::NoEditTriggers);
  view->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
  view->setUniformItemSizes(true);
  auto* lines = new PreviewLines(view);
  view->setModel(lines);
  view->setItemDelegate(new LineDelegate(view, lines));
  right->addWidget(view);
  split->addWidget(pane);
  split->setChildrenCollapsible(false);
  split->setSizes({310, 560});
  layout->addWidget(split, 1);
  auto* review = note(tr("Check the files before you share them."));
  auto heading = review->font();
  heading.setBold(true);
  review->setFont(heading);
  auto* counts = note({});
  counts->setObjectName("diagnosticCounts");
  auto* hint = note({});
  note(tr("IDs, times and system details remain. Anyone can see attachments to a public issue. "
          "Nothing is sent automatically."));
  auto* buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Close);
  auto* saveButton = buttons->button(QDialogButtonBox::Save);
  saveButton->setText(tr("Save ZIP…"));
  auto* folder = buttons->addButton(tr("Open Folder"), QDialogButtonBox::ActionRole);
  folder->hide();
  layout->addWidget(buttons);
  for (auto* button : dialog->findChildren<QPushButton*>()) button->setAutoDefault(false);
  saveButton->setDefault(true);
  const auto state = std::make_shared<PreviewState>();
  auto updateSave = [=, this] {
    if (state->package && !state->saving && !state->library.isEmpty() &&
        (state->id != libraryId || state->library != libraryPath) && !state->stale) {
      state->stale = true;
      status->setText(tr("The library changed. Refresh before saving."));
    }
    if (!state->saving) library->setEnabled(hasLibrary() || library->isChecked());
    saveButton->setEnabled(state->package && !state->stale && !state->saving);
  };
  auto* monitor = new QTimer(dialog);
  connect(monitor, &QTimer::timeout, dialog, updateSave);
  monitor->start(200);
  connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
  connect(dialog, &QDialog::finished, this, [=, this] {
    monitor->stop();
    state->preparation.request_stop();
    state->search.request_stop();
    state->package.reset();
    lines->select();
    exportDialog = nullptr;
    dialog->setObjectName({});
    dialog->deleteLater();
  });
  connect(folder, &QPushButton::clicked, dialog, [=] {
    if (!QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(state->saved).absolutePath())))
      status->setText(tr("Could not open the folder."));
  });
  auto resetSearch = [=] {
    state->search.request_stop();
    lines->match = std::string_view::npos;
    view->viewport()->update();
    next->setEnabled(!find->text().isEmpty() && !lines->text.empty());
    copy->setEnabled(view->selectionModel()->hasSelection());
  };
  connect(files, &QListWidget::currentItemChanged, dialog, [=](QListWidgetItem* item) {
    if (item) lines->select(state->package, item->data(Qt::UserRole).toString().toStdString());
    else lines->select();
    resetSearch();
    view->scrollToTop();
    view->horizontalScrollBar()->setValue(0);
  });
  connect(view->selectionModel(), &QItemSelectionModel::selectionChanged, dialog, [=] {
    copy->setEnabled(view->selectionModel()->hasSelection());
  });
  connect(copy, &QPushButton::clicked, dialog, [=] {
    auto rows = view->selectionModel()->selectedIndexes();
    std::sort(rows.begin(), rows.end());
    QByteArray result;
    for (const auto& index : rows) {
      const auto bytes = lines->line(index.row());
      result.append(bytes.data(), qsizetype(bytes.size()));
    }
    if (!result.isEmpty()) QApplication::clipboard()->setText(QString::fromUtf8(result));
  });
  auto* copyKeys = new QShortcut(QKeySequence::Copy, view);
  copyKeys->setContext(Qt::WidgetShortcut);
  connect(copyKeys, &QShortcut::activated, copy, &QPushButton::click);
  connect(new QShortcut(QKeySequence::Find, dialog), &QShortcut::activated, dialog, [find] {
    find->setFocus();
    find->selectAll();
  });
  connect(find, &QLineEdit::textChanged, dialog, resetSearch);
  connect(find, &QLineEdit::returnPressed, next, &QPushButton::click);
  connect(new QShortcut(QKeySequence::FindNext, dialog), &QShortcut::activated, next, &QPushButton::click);
  connect(next, &QPushButton::clicked, dialog, [=, this] {
    next->setEnabled(false);
    state->search = std::stop_source{};
    auto token = state->search.get_token();
    const auto from = lines->match == lines->text.npos ? 0 : lines->match + lines->length;
    diagnosticWorker.start([=, this, keep = lines->package, text = lines->text, query = find->text().toStdString()] {
      if (token.stop_requested()) return;
      auto pos = text.find(query, from);
      if (pos == text.npos && from) pos = text.find(query);
      QMetaObject::invokeMethod(this, [=] {
        if (token.stop_requested()) return;
        next->setEnabled(true);
        if (pos == text.npos) {
          QToolTip::showText(find->mapToGlobal(find->rect().bottomLeft()), tr("No matches"), find);
          return;
        }
        lines->match = pos;
        lines->length = query.size();
        const int rowIndex = int(std::upper_bound(lines->offsets.begin(), lines->offsets.end(), pos) -
                                 lines->offsets.begin()) - 1;
        const auto index = lines->index(rowIndex, 0);
        view->setCurrentIndex(index);
        view->scrollTo(index);
        const auto start = lines->offsets[rowIndex];
        const auto column = QString::fromUtf8(lines->text.data() + start, qsizetype(pos - start)).size();
        view->horizontalScrollBar()->setValue(std::max(0, int(column * view->fontMetrics().horizontalAdvance('M')) -
                                                          view->viewport()->width() / 3));
        view->viewport()->update();
      });
    });
  });

  auto* issues = new QPlainTextEdit;
  issues->setReadOnly(true);
  issues->setAccessibleName(tr("Unavailable sources and warnings"));
  issues->setMaximumHeight(issues->fontMetrics().height() * 3 + 12);
  layout->insertWidget(layout->indexOf(split), issues);
  auto prepare = [=, this] {
    if (state->saving) return;
    state->preparation.request_stop();
    state->preparation = std::stop_source{};
    const auto token = state->preparation.get_token();
    state->package.reset();
    state->stale = false;
    if (auto* item = files->currentItem()) state->shown = item->data(Qt::UserRole).toString();
    files->clear();
    lines->select();
    resetSearch();
    counts->clear();
    folder->hide();
    issues->hide();
    status->setText(tr("Preparing…"));
    if (!hasLibrary()) library->setChecked(false);
    state->library = library->isChecked() ? libraryPath : QString{};
    state->id = library->isChecked() ? libraryId : QString{};
    updateSave();
    const auto mode = period->currentIndex();
    QString advice = mode ? tr("Logs can cover earlier sessions and other libraries.") : QString();
    if (mode && !fileLog) advice += " " + tr("Logging is off. Existing logs can still be included.");
    if (mode && !library->isChecked()) advice += " " + tr("Logs may still mention library operations.");
    hint->setText(advice);
    hint->setVisible(mode != 0);
    app::DiagnosticOptions request;
    if (!state->library.isEmpty()) request.library = state->library.toStdU16String();
    request.include_logs = mode != 0;
    diagnosticWorker.start([=, this, directory = logDirectory, sink = fileLog]() mutable {
      // A rapid series of choices must not build several large packages at once.
      static std::mutex preparing;
      const std::lock_guard lock(preparing);
      if (token.stop_requested()) return;
      if (mode == 1 || mode == 2)
        request.since = QDateTime::currentDateTimeUtc().addDays(mode == 1 ? -1 : -7)
                            .toString(Qt::ISODateWithMs).toStdString();
      if (request.include_logs) {
        app::flush_file_log(sink);
        if (directory.isEmpty() || !QDir(directory).exists()) request.include_logs = false;
        else request.log_directory = directory.toStdU16String();
      }
      auto result = app::prepare_diagnostics(request, token);
      if (token.stop_requested()) return;
      QMetaObject::invokeMethod(this, [=, this, result = std::move(result)] {
        if (token.stop_requested()) return;
        if (!result) {
          status->setText(guiMessage(result.error()));
          recordMessage(status->text(), Level::error, result.error().message_id);
          return;
        }
        state->package = *result;
        const auto& report = state->package->report;
        status->clear();
        QStringList problems;
        if (mode && !report.logs_available) problems << tr("Logs unavailable.");
        for (const auto& source : report.unavailable)
          problems << tr("Unavailable %1 — %2 (%3)").arg(QString::fromStdString(source.source_kind),
                   QString::fromStdString(source.name), QString::fromStdString(source.reason));
        issues->setPlainText(problems.join('\n'));
        issues->setVisible(!problems.isEmpty());
        for (const auto& [name, data] : state->package->files) {
          const auto key = QString::fromStdString(name);
          const auto display = key.section('/', -1) + "    " + dataSizeText(double(data.size()));
          auto* item = new QListWidgetItem(display);
          item->setData(Qt::UserRole, key);
          item->setToolTip(key);
          files->addItem(item);
        }
        counts->setText(tr("Replaced %1, %2, %3 and %4.")
                            .arg(report.path_replacements == 1 ? tr("1 path") : tr("%1 paths").arg(report.path_replacements),
                                 report.name_replacements == 1 ? tr("1 name") : tr("%1 names").arg(report.name_replacements),
                                 report.user_replacements == 1 ? tr("1 user") : tr("%1 users").arg(report.user_replacements),
                                 report.host_replacements == 1 ? tr("1 host") : tr("%1 hosts").arg(report.host_replacements)) +
                        " " + tr("To share a few lines, select and copy them here."));
        int current = 0;  // A refresh keeps the file that was being read.
        for (int i = 0; i < files->count(); ++i)
          if (files->item(i)->data(Qt::UserRole).toString() == state->shown) current = i;
        files->setCurrentRow(current);
        updateSave();
      });
    });
  };
  connect(period, &QComboBox::currentIndexChanged, dialog, prepare);
  connect(library, &QCheckBox::clicked, dialog, prepare);
  connect(refresh, &QPushButton::clicked, dialog, prepare);
  connect(buttons, &QDialogButtonBox::accepted, dialog, [=, this] {
    updateSave();
    if (!saveButton->isEnabled()) return;
    const auto preview = state->package;
    const auto base = "am-diagnostics-" + QDate::currentDate().toString("yyyyMMdd") + ".zip";
    const auto suggested = diagnosticFolder.isEmpty() ? base : QDir(diagnosticFolder).filePath(base);
    QString target;
    QPointer<QDialog> guard(dialog);
    if (options.chooseDiagnosticZip) target = options.chooseDiagnosticZip(suggested);
    else {
      QFileDialog picker(dialog, tr("Save ZIP"), suggested, tr("ZIP files (*.zip)"));
      picker.setAcceptMode(QFileDialog::AcceptSave);
      picker.setDefaultSuffix("zip");
      if (picker.exec()) target = picker.selectedFiles().value(0);
    }
    if (!guard || target.isEmpty() || state->package != preview) return;
    updateSave();
    if (!saveButton->isEnabled()) return;
    if (!target.endsWith(".zip", Qt::CaseInsensitive) || !QDir::isAbsolutePath(target)) {
      status->setText(tr("Choose a local ZIP file."));
      return;
    }
    diagnosticFolder = QFileInfo(target).absolutePath();
    state->saving = true;
    auto enable = [=](bool value) {
      for (QWidget* w : std::initializer_list<QWidget*>{period, library, refresh}) w->setEnabled(value);
      updateSave();
    };
    enable(false);
    folder->hide();
    status->setText(tr("Exporting…"));
    const auto token = state->preparation.get_token();
    app::DiagnosticOptions output;
    output.output = target.toStdU16String();
    if (!logDirectory.isEmpty()) output.log_directory = logDirectory.toStdU16String();
    if (!libraryPath.isEmpty()) output.library = libraryPath.toStdU16String();
    // Capture whether the chooser confirmed replacement before queueing work.
    const bool existing = QFileInfo::exists(target);
    diagnosticWorker.start([=, this]() mutable {
      auto save = [&]() -> am::Result<app::DiagnosticReport> {
        if (existing) {
          auto confirmed = app::diagnostic_replacement(output);
          if (!confirmed) return confirmed.error();
          output.replacement = *confirmed;
        }
        return app::save_diagnostics(*preview, output);
      };
      auto result = save();
      const bool denied = existing && !output.replacement;
      QMetaObject::invokeMethod(this, [=, this, result = std::move(result)] {
        const auto summary = result ? tr("ZIP saved.") :
            denied ? tr("Choose a regular local ZIP outside libraries and log folders.") :
            result.error().message_id == "am.diag.output_exists" ?
              tr("The destination changed. Choose the ZIP again.") : guiMessage(result.error());
        if (result) recordMessage(summary);
        else recordMessage(summary, Level::error, result.error().message_id);
        if (result)
          for (const auto& issue : result->warnings) warn(guiMessage(issue), issue.message_id);
        if (token.stop_requested()) return;
        state->saving = false;
        status->setText(summary);
        if (result) {
          state->saved = target;
          folder->show();
          for (const auto& issue : result->warnings) {
            issues->appendPlainText(guiMessage(issue));
            issues->show();
          }
        }
        enable(true);
      });
    });
  });
  prepare();
  dialog->show();
}
