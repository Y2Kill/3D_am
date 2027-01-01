#include "window_rules.hpp"
#include "asset_model.hpp"
#include "window.hpp"
#include "catalog.hpp"
#include "inspector.hpp"
#include "draft_queue.hpp"
#include "bulk_controller.hpp"
#include "tag_manager.hpp"
#include "am/application/export_service.hpp"
#include <QLineEdit>
#include <QStackedWidget>
#include <QItemSelectionModel>
#include <QStatusBar>
#include "connections.hpp"
#include "job_center.hpp"
#include "search.hpp"
#include "translations.hpp"
#include "am/application/library_service.hpp"
#include "am/application/window_owner.hpp"
#include <QDesktopServices>
#include <QFileDialog>
#include <QMenu>
#include <QMessageBox>
#include <QApplication>
#include <QClipboard>
#include <QFormLayout>
#include <QUrl>
#include <QLabel>

namespace {
using Ref = query::LibraryRef;
QString folder(const Ref& ref) { return QString::fromStdU16String(ref.path.u16string()); }
QString title(const Ref& ref) {
  return ref.name.empty() ? QDir(folder(ref)).dirName() : QString::fromStdString(ref.name);
}
}

bool sameFolder(const std::filesystem::path& a, const std::filesystem::path& b) {
  // Compare text only: a dead network path must not block the window.
  const auto clean = [](const auto& p) {
    return QDir::cleanPath(QString::fromStdU16String(std::filesystem::absolute(p).lexically_normal().generic_u16string()));
  };
#ifdef Q_OS_WIN
  return clean(a).compare(clean(b), Qt::CaseInsensitive) == 0;
#else
  return clean(a) == clean(b);
#endif
}

void MainWindow::saveList() {
  auto& profile = config.data;
  const auto& refs = config.libraries.entries;
  profile.library_id = refs.empty() ? std::string{} : refs.front().library_id;
  profile.library_path = refs.empty() ? std::filesystem::path{} : refs.front().path;
  profile.last_id = profile.library_id;
  save(File::libraries);
  save(File::ui);
  connections->sync(config.libraries, true);
}

void MainWindow::connectLibrary(const std::string& expectedId, QString path) {
  if (options.safe) return;
  if (path.isEmpty()) path = QFileDialog::getExistingDirectory(this, expectedId.empty() ? tr("Connect Library") : tr("Locate Library"));
  if (path.isEmpty()) return;
  Ref ref{expectedId, QDir::cleanPath(path).toStdU16String(), {}};
  libraryWorker.start([this, ref, policy = options.discovery] {
    auto result = query::open_libraries({ref}, {}, policy);
    auto handle = result ? result->front().handle : nullptr;
    auto failure = result ? result->front().message_id : result.error().message_id;
    QMetaObject::invokeMethod(this, [this, ref, handle, failure] {
      if (closed) return;
      if (!handle) return warn(guiMessage(failure), failure);
      auto& list = config.libraries;
      auto added = ref.library_id.empty() ? list.connect(*handle) : list.relocate(ref.library_id, *handle);
      if (!added) {
        auto text = guiMessage(added.error());
        if (added.error().message_id == "am.query.duplicate_library")
          text += "\n" + QString::fromStdString(added.error().ctx.detail);
        warn(text, added.error().message_id);
        return;
      }
      const auto& entry = *std::ranges::find(list.entries, handle->config().library_id, &Ref::library_id);
      connections->adopt(entry, handle);
      saveList();
      if (!hasLibrary() && !opening && list.entries.front().library_id == entry.library_id)
        openLibrary(folder(entry), QString::fromStdString(entry.library_id));
    }, Qt::QueuedConnection);
  });
}

void MainWindow::disconnectLibrary(std::string id) {
  if (options.safe || opening || switching) return;
  const auto& refs = config.libraries.entries;
  auto found = std::ranges::find(refs, id, &Ref::library_id);
  if (found == refs.end() || !rules::ask(this, "disconnect", tr("Disconnect Library"),
      tr("Disconnect library “%1”?").arg(title(*found)),
      tr("It will be removed from your library list. Its files will stay on disk."), tr("Disconnect"))) return;
  const bool current = libraryId.toStdString() == id;
  if (current) {
    if (!finishLibrary(Leave::disconnect)) return;
    ++generation;
    timer.stop();
    polling = false;
    logLibraryClose();
    if (manager) manager->close();
    bulk->reset();
    drafts->reset();
    libraryPath.clear();
    libraryId.clear();
    libraryLabel->clear();
    catalog->open({}, {});
    showStartPage(tr("Open a library."));
  }
  config.libraries.disconnect(id);
  if (config.data.startup_library == id) config.data.startup_library.clear();
  saveList();
  if (current && !config.libraries.entries.empty()) {
    const auto next = config.libraries.entries.front();
    openLibrary(folder(next), QString::fromStdString(next.library_id));
  }
  refresh();
}

void MainWindow::renameLibrary() {
  if (!available("library.rename")) return;
  QStringList taken;
  for (const auto& ref : config.libraries.entries)
    if (ref.library_id != libraryId.toStdString()) taken << title(ref).trimmed();
  rules::requestName(this, "renameLibrary", tr("Rename Library"), tr("Library name"), tr("Rename"),
      title(config.libraries.entries.front()), taken, tr("Another library has this name."), [this](QString name) {
      libraryWorker.start([this, source = owner, name, path = libraryPath, epoch = generation] {
        auto result = source->exclusive([&]() -> am::Result<void> {
          auto changed = app::rename_library(path.toStdU16String(), name.toStdString(), source->library_id());
          if (!changed) return changed.error();
          return {};
        });
        QMetaObject::invokeMethod(this, [this, result, epoch, name] {
          auto* dialog = rules::NameDialog::pending(this);
          if (closed || epoch != generation) {
            if (dialog) dialog->complete(tr("The current library has changed."));
            return;
          }
          if (dialog) dialog->complete(result ? QString() : guiMessage(result.error()));
          if (!result) return;
          config.libraries.entries.front().name = name.toStdString();
          setStatus(libraryLabel, name);
          catalog->searchBar->libraryNodes();
          connections->poll();
        }, Qt::QueuedConnection);
      });
  });
}

void MainWindow::libraryProperties(const std::string& id) {
  const auto& list = config.libraries.entries;
  auto it = std::ranges::find(list, id, &Ref::library_id);
  if (it == list.end()) return;
  const auto ref = *it;
  auto* box = new QDialog(this);
  box->setWindowTitle(tr("Library Properties"));
  box->setAttribute(Qt::WA_DeleteOnClose);
  box->setObjectName("libraryProperties");
  auto* layout = new QVBoxLayout(box);
  rules::applySpacing(layout);
  auto* form = new QFormLayout;
  form->setRowWrapPolicy(QFormLayout::WrapLongRows);
  layout->addLayout(form);
  form->setContentsMargins(0, 0, 0, 0);
  auto field = [&](QString caption, QString text = {}) {
    auto* label = new QLabel;
    label->setTextFormat(Qt::PlainText);
    label->setWordWrap(true);
    label->setText(text);
    label->setAccessibleName(caption);
    form->addRow(caption, label);
    return label;
  };
  field(tr("Name"), title(ref));
  auto* row = new QHBoxLayout;
  auto* path = new QLineEdit(QDir::toNativeSeparators(folder(ref)));
  path->setReadOnly(true);
  path->setAccessibleName(tr("Folder"));
  rules::displayPath(path);
  row->addWidget(path);
  auto* show = new QPushButton(tr("Show in Folder"));
  show->setEnabled(false);
  connect(show, &QPushButton::clicked, box, [ref] { QDesktopServices::openUrl(QUrl::fromLocalFile(folder(ref))); });
  row->addWidget(show);
  form->addRow(tr("Folder"), row);
  auto* assets = field(tr("Assets"));
  auto* size = field(tr("Size on disk"), tr("Calculating…"));
  size->setObjectName("librarySize");
  auto* drive = field(tr("Drive"));
  auto* access = field(tr("Access"));
  access->setObjectName("libraryAccess");
  auto* versions = field(tr("Versions"));
  for (auto* w : {static_cast<QWidget*>(versions), form->labelForField(versions)})
    w->setForegroundRole(QPalette::PlaceholderText);
  auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close);
  auto* copy = buttons->addButton(tr("Copy"), QDialogButtonBox::ActionRole);
  copy->setObjectName("copyProperties");
  buttons->setMinimumWidth(rules::questionWidth - 2 * rules::margin);
  copy->setEnabled(false);
  copy->setToolTip(tr("Copy details without the library name or folder."));
  layout->addWidget(buttons);
  show->setAutoDefault(false);
  copy->setAutoDefault(false);
  buttons->button(QDialogButtonBox::Close)->setDefault(true);
  buttons->button(QDialogButtonBox::Close)->setFocus();
  connect(buttons, &QDialogButtonBox::rejected, box, &QDialog::reject);
  connect(copy, &QPushButton::clicked, box, [=] {
    QStringList lines;
    for (auto* label : {assets, size, drive, access, versions}) {
      if (!label->isVisible() || (label == size && !size->property("complete").toBool())) continue;
      lines << label->accessibleName() + ": " + label->text();
    }
    QApplication::clipboard()->setText(lines.join('\n'));
  });
  auto unavailable = [=](QString reason) {
    for (auto* label : {assets, size, drive, versions}) form->setRowVisible(label, false);
    access->setText(reason);
    copy->setEnabled(true);
    rules::sizeToContents(*box);
  };
  std::stop_source cancel;
  connect(box, &QDialog::finished, box, [cancel]() mutable { cancel.request_stop(); });
  const auto token = cancel.get_token();
  rules::sizeToContents(*box);
  box->open();
  if (id != libraryId.toStdString() && !connections->reason(id).isEmpty())
    return unavailable(connections->reason(id));
  diagnosticWorker.start([=, this, target = QPointer<QDialog>(box)] {
    const auto info = app::inspect_library(ref.path);
    const bool valid = info && info->value.at("library_id") == ref.library_id;
    QMetaObject::invokeMethod(this, [=, this] {
      if (!target || token.stop_requested()) return;
      if (!valid) return unavailable(info ? guiMessage("am.query.wrong_library") : guiMessage(info.error().message_id));
      const auto& doc = info->value;
      const auto& db = doc.at("databases");
      const auto& caps = doc.at("capabilities");
      const auto why = doc.value("write_unavailable_reason", "");
      auto value = [](const auto& v) { return v.is_null() ? QStringLiteral("—") : QString::fromStdString(v.dump()); };
      assets->setText(value(doc.at("indexed_assets")));
      auto type = caps.value("remote", false) ? tr("Remote") : tr("Local");
      const auto fs = QString::fromStdString(caps.value("filesystem", ""));
      drive->setText(fs.isEmpty() ? type : type + ", " + fs);
      access->setText(why == "locked" ? tr("Busy") :
          !why.empty() || options.safe || libraryId.toStdString() != ref.library_id ? tr("Read-only") : tr("Writable"));
      versions->setText(tr("library %1, catalog %2, user data %3, jobs %4")
          .arg(value(doc.at("schema_version")), value(db.at("index").at("user_version")),
               value(db.at("userdata").at("user_version")), value(db.at("state").at("user_version"))));
      // Reserve both lines at the minimum width before the user shrinks the form.
      const int available = buttons->minimumWidth() - form->labelForField(size)->sizeHint().width() - rules::margin;
      versions->setMinimumHeight(versions->heightForWidth(available));
      show->setEnabled(true);
      copy->setEnabled(true);
      rules::sizeToContents(*target);
    }, Qt::QueuedConnection);
    if (!valid || token.stop_requested()) return;
    qint64 bytes = 0;
    std::error_code ec;
    for (std::filesystem::recursive_directory_iterator i(ref.path, ec), end; !ec && i != end; i.increment(ec)) {
      if (token.stop_requested()) return;
      if (std::filesystem::is_regular_file(i->symlink_status(ec))) bytes += static_cast<qint64>(i->file_size(ec));
      if (ec) break;
    }
    QMetaObject::invokeMethod(this, [=] {
      if (!target || token.stop_requested()) return;
      size->setText(ec ? tr("Unknown") : dataSizeText(double(bytes)));
      size->setProperty("complete", true);
    }, Qt::QueuedConnection);
  });
}

void MainWindow::makeCurrent(std::string id, QString asset) {
  if (opening || switching || finishing || id == libraryId.toStdString()) return;
  const auto& list = config.libraries.entries;
  auto it = std::ranges::find(list, id, &Ref::library_id);
  if (it == list.end()) return;
  switching = true;
  refresh();
  // The old owner and selection stay intact while checking the target.
  libraryWorker.start([this, epoch = generation, ref = *it, asset] {
    const auto path = folder(ref);
    const auto target = QString::fromStdString(ref.library_id);
    const auto snapshot = inspect(path, false, target, options.safe);
    QMetaObject::invokeMethod(this, [this, epoch, snapshot, target, path, asset] {
      switching = false;
      if (closed || epoch != generation || finishing) return;
      refresh();
      const auto& refs = config.libraries.entries;
      auto live = std::ranges::find(refs, target.toStdString(), &Ref::library_id);
      if (live == refs.end() || folder(*live) != path) return;
      if (!snapshot.error.isEmpty()) {
        // Editing a foreign asset keeps its status message. Choosing a library offers another one.
        if (!asset.isEmpty()) return warn(snapshot.error, snapshot.messageId);
        recordMessage(snapshot.error, am::log::Level::warning, snapshot.messageId);
        return showOpenError(snapshot, path);
      }
      if (snapshot.index != Snapshot::Index::ready && snapshot.index != Snapshot::Index::check)
        return warn(tr("The library index needs an update."));
      if (!asset.isEmpty()) {
        if (options.safe || snapshot.readOnly) return warn(tr("Cannot edit this library. It is read-only."));
        if (snapshot.locked) return warn(tr("The library is locked by another process. Close it there and retry."));
        if (catalog->selectedAsset() != asset || !catalog->foreignSelection() ||
            catalog->model->row(catalog->selection->selection().first().top()).library != target) return;
      }
      auto* bar = catalog->searchBar;
      const auto saved = bar->query;
      const auto text = bar->edit->text();
      const bool browsing = hasLibrary();
      if (!finishLibrary(Leave::change)) return;
      rememberSelection();
      cancelIndexUpdate();
      logLibraryClose();
      openTime.restart();
      if (manager) manager->close();
      bulk->reset();
      drafts->reset();
      ++generation;
      timer.stop();
      polling = false;
      libraryPath = path;
      expected = target;
      errorText.clear();
      catalog->open({}, {});
      // A session check completes asynchronously. Resume only for this switch.
      libraryId.clear();
      libraryLabel->clear();
      connect(this, &MainWindow::libraryReady, this, [this, next = generation, target, bar, saved, text, browsing, asset] {
        if (generation != next || libraryId != target) return;
        saveList();
        if (browsing) bar->resume(saved, text);
        if (!asset.isEmpty()) {
          editAfterSwitch = asset;
          catalog->selectIds({asset}, false, true);
        }
      }, Qt::SingleShotConnection);
      applySnapshot(snapshot, false);
    }, Qt::QueuedConnection);
  });
}

void MainWindow::editOther() {
  if (!available("asset.switch_edit")) return;
  const auto& row = catalog->model->row(catalog->selection->selection().first().top());
  makeCurrent(row.library.toStdString(), row.id);
}

void MainWindow::exportSelection() {
  std::map<std::string, app::ExportOptions> batches;
  std::map<std::string, std::filesystem::path> paths;
  for (const auto& index : catalog->selection->selectedRows()) {
    const auto& row = catalog->model->row(index.row());
    const auto id = row.library.toStdString();
    paths[id] = (row.root.isEmpty() ? libraryPath : row.root).toStdU16String();
    batches[id].request.asset_ids.push_back(row.id.toStdString());
  }
  const auto destination = QFileDialog::getExistingDirectory(this, tr("Export Selected Assets"));
  if (destination.isEmpty()) return;
  for (const auto& ref : config.libraries.entries) {
    const auto relative = QDir(folder(ref)).relativeFilePath(destination);
    if (!QDir::isAbsolutePath(relative) && relative != ".." && !relative.startsWith("../"))
      return warn(tr("Choose an export folder outside all libraries."));
  }
  diagnosticWorker.start([this, batches, paths, destination]() mutable {
    QString error;
    for (auto& [id, batch] : batches) {
      batch.library.mode = am::library::Mode::read_only;
      batch.request.target_dir = destination.toStdU16String();
      batch.request.on_conflict = am::exporting::ConflictPolicy::rename;
      auto cat = am::catalog::Catalog::open(paths.at(id), batch.library);
      if (!cat) { error = guiMessage(cat.error()); break; }
      if (cat->library().config().library_id != id) { error = guiMessage("am.query.wrong_library"); break; }
      auto result = am::exporting::export_direct(*cat, batch.request);
      if (!result) { error = guiMessage(result.error()); break; }
      for (const auto& item : result->at("assets"))
        if (item.at("status") != "exported") error = tr("Some assets could not be exported.");
    }
    QMetaObject::invokeMethod(this, [this, error] {
      if (!error.isEmpty()) warn(error);
      else statusBar()->showMessage(tr("Export complete."), rules::notificationMs);
    }, Qt::QueuedConnection);
  });
}

void MainWindow::libraryMenu(QWidget* parent, QPoint pos, std::string id) {
  const auto& list = config.libraries.entries;
  auto it = std::ranges::find(list, id, &Ref::library_id);
  if (it == list.end()) return;
  auto* menu = new QMenu(parent);
  menu->setObjectName("libraryNodeMenu");
  menu->setAttribute(Qt::WA_DeleteOnClose);
  const bool current = id == libraryId.toStdString();
  const bool online = current || connections->reason(id).isEmpty();
  menu->addAction(tr("Make Current"), this, [this, id] { makeCurrent(id); })->setEnabled(!current && online);
  if (current) menu->addAction(actions.at("library.rename"));
  if (!online) {
    menu->addAction(tr("Retry"), this, [this, id] { connections->retry(id); });
    menu->addAction(tr("Locate…"), this, [this, id] { connectLibrary(id); })->setEnabled(!options.safe);
  }
  menu->addAction(tr("Properties"), this, [this, id] { libraryProperties(id); });
  menu->addAction(tr("Show in Folder"), this, [path = folder(*it)] {
    QDesktopServices::openUrl(QUrl::fromLocalFile(path));
  })->setEnabled(online);
  menu->addSeparator();
  menu->addAction(tr("Disconnect…"), this, [this, id] { disconnectLibrary(id); })->setEnabled(!options.safe);
  menu->popup(pos);
}
