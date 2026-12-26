#include "window.hpp"
#include "catalog.hpp"
#include "connections.hpp"
#include "job_center.hpp"
#include "search.hpp"
#include "translations.hpp"
#include "am/application/library_service.hpp"
#include "am/application/window_owner.hpp"
#include <QDesktopServices>
#include <QFileDialog>
#include <QInputDialog>
#include <QMenu>
#include <QMessageBox>
#include <QUrl>
#include <QLabel>

namespace {
using Ref = query::LibraryRef;
QString folder(const Ref& ref) { return QString::fromStdU16String(ref.path.u16string()); }
QString title(const Ref& ref) {
  return ref.name.empty() ? QDir(folder(ref)).dirName() : QString::fromStdString(ref.name);
}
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
  if (QMessageBox::question(this, tr("Disconnect Library"),
      tr("Disconnect this library? Its files will stay on disk.")) != QMessageBox::Yes) return;
  const bool current = libraryId.toStdString() == id;
  if (current) {
    if (!finishLibrary()) return;
    ++generation;
    timer.stop();
    polling = false;
    logLibraryClose();
    libraryPath.clear();
    libraryId.clear();
    libraryLabel->clear();
    catalog->open({}, {});
    showStartPage(tr("Open a library."));
  }
  config.libraries.disconnect(id);
  saveList();
  if (current && !config.libraries.entries.empty()) {
    const auto next = config.libraries.entries.front();
    openLibrary(folder(next), QString::fromStdString(next.library_id));
  }
  refresh();
}

void MainWindow::renameLibrary() {
  if (!available("library.rename")) return;
  const auto name = QInputDialog::getText(this, tr("Rename Library"), tr("Library name"), QLineEdit::Normal,
                                         title(config.libraries.entries.front())).trimmed();
  if (name.isEmpty()) return;
  libraryWorker.start([this, source = owner, name, path = libraryPath, epoch = generation] {
    auto result = source->exclusive([&]() -> am::Result<void> {
      auto changed = app::rename_library(path.toStdU16String(), name.toStdString(), source->library_id());
      if (!changed) return changed.error();
      return {};
    });
    QMetaObject::invokeMethod(this, [this, result, epoch, name] {
      if (closed || epoch != generation) return;
      if (!result) return warn(guiMessage(result.error()), result.error().message_id);
      config.libraries.entries.front().name = name.toStdString();
      setStatus(libraryLabel, name);
      catalog->searchBar->libraryNodes();
      connections->poll();
    }, Qt::QueuedConnection);
  });
}

void MainWindow::libraryProperties(const std::string& id) {
  const auto& list = config.libraries.entries;
  auto it = std::ranges::find(list, id, &Ref::library_id);
  if (it == list.end()) return;
  const auto ref = *it;
  auto* box = new QMessageBox(QMessageBox::Information, tr("Library Properties"), title(ref),
                              QMessageBox::Ok, this);
  box->setTextFormat(Qt::PlainText);
  box->setAttribute(Qt::WA_DeleteOnClose);
  box->setObjectName("libraryProperties");
  box->setInformativeText(folder(ref) + "\n" + tr("Reading…"));
  box->open();
  diagnosticWorker.start([this, target = QPointer<QMessageBox>(box), ref] {
    auto info = app::inspect_library(ref.path);
    qint64 size = 0;
    std::error_code ec;
    for (std::filesystem::recursive_directory_iterator i(ref.path, ec), end; info && !ec && i != end; i.increment(ec)) {
      if (i->is_regular_file(ec)) size += static_cast<qint64>(i->file_size(ec));
      if (ec) break;
    }
    QMetaObject::invokeMethod(this, [this, target, ref, info, size, ec] {
      if (!target) return;
      QString text = folder(ref) + "\n";
      if (!info) text += guiMessage(info.error());
      else if (info->value.at("library_id") != ref.library_id) text += guiMessage("am.query.wrong_library");
      else {
        const auto& doc = info->value;
        auto value = [](const auto& v) { return v.is_null() ? QStringLiteral("—") : QString::fromStdString(v.dump()); };
        const auto& db = doc.at("databases");
        const auto& caps = doc.at("capabilities");
        const auto why = doc.value("write_unavailable_reason", "");
        text += tr("Assets: %1\nSize on disk: %2\nVersions: library %3, catalog %4, user data %5, jobs %6\nDrive: %7\nAccess: %8")
            .arg(value(doc.at("indexed_assets")), ec ? tr("Unknown") : QLocale().formattedDataSize(size),
                 value(doc.at("schema_version")), value(db.at("index").at("user_version")),
                 value(db.at("userdata").at("user_version")), value(db.at("state").at("user_version")),
                 QString::fromStdString(caps.value("filesystem", "")),
                 why == "locked" ? tr("Busy") : !why.empty() || options.safe || libraryId.toStdString() != ref.library_id
                   ? tr("Read-only") : tr("Writable"));
      }
      target->setInformativeText(text);
    }, Qt::QueuedConnection);
  });
}

void MainWindow::makeCurrent(std::string id, QString) {
  const auto& list = config.libraries.entries;
  auto it = std::ranges::find(list, id, &Ref::library_id);
  if (it != list.end()) openLibrary(folder(*it), QString::fromStdString(id));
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
  menu->addAction(tr("Properties"), this, [this, id] { libraryProperties(id); })->setEnabled(online);
  menu->addAction(tr("Show in Folder"), this, [path = folder(*it)] {
    QDesktopServices::openUrl(QUrl::fromLocalFile(path));
  })->setEnabled(online);
  menu->addSeparator();
  menu->addAction(tr("Disconnect"), this, [this, id] { disconnectLibrary(id); })->setEnabled(!options.safe);
  menu->popup(pos);
}
