#include "folder_picker.hpp"
#include <QAbstractItemView>
#include <QDir>
#include <QDialogButtonBox>
#include <QFileSystemModel>
#include <QLineEdit>
#include <QTreeView>
#include <QVBoxLayout>
#include <QFileDialog>
#include <QGuiApplication>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shobjidl.h>
#include <wrl/client.h>
#endif

#ifdef _WIN32
namespace {
using Microsoft::WRL::ComPtr;
// Qt has already initialized COM on the GUI thread. Returns false when the dialog cannot be shown at all.
bool nativeFolders(QWidget* parent, const QString& title, QStringList& result, bool multi, const QString& initial) {
  ComPtr<IFileOpenDialog> dialog;
  FILEOPENDIALOGOPTIONS options = 0;
  if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog))) ||
      FAILED(dialog->GetOptions(&options))) return false;
  options |= FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST | FOS_NOCHANGEDIR;
  if (multi) options |= FOS_ALLOWMULTISELECT;
  else options = (options & ~FOS_ALLOWMULTISELECT) | FOS_DONTADDTORECENT;
  if (FAILED(dialog->SetOptions(options))) return false;
  if (!initial.isEmpty()) {
    ComPtr<IShellItem> folder;
    const auto path = QDir::toNativeSeparators(initial);
    if (SUCCEEDED(SHCreateItemFromParsingName(reinterpret_cast<const wchar_t*>(path.utf16()),
                                               nullptr, IID_PPV_ARGS(&folder))))
      dialog->SetFolder(folder.Get());
  }
  dialog->SetTitle(reinterpret_cast<const wchar_t*>(title.utf16()));
  const auto shown = dialog->Show(reinterpret_cast<HWND>(parent->window()->winId()));
  if (shown == HRESULT_FROM_WIN32(ERROR_CANCELLED)) return true;
  ComPtr<IShellItemArray> items;
  DWORD count = 0;
  if (FAILED(shown) || FAILED(dialog->GetResults(&items)) || FAILED(items->GetCount(&count))) return false;
  for (DWORD i = 0; i < count; ++i) {
    ComPtr<IShellItem> item;
    PWSTR name = nullptr;
    if (FAILED(items->GetItemAt(i, &item)) || FAILED(item->GetDisplayName(SIGDN_FILESYSPATH, &name))) continue;
    result.append(QDir::fromNativeSeparators(QString::fromWCharArray(name)));
    CoTaskMemFree(name);
  }
  return true;
}
}  // namespace
#endif

QStringList pickFolders(QWidget* parent, const QString& title) {
#ifdef _WIN32
  QStringList result;
  if (QGuiApplication::platformName() == "windows" && nativeFolders(parent, title, result, true, {})) return result;
#endif
  // Native Linux dialogs reached through Qt select one folder, so use the Qt dialog there.
  QFileDialog dialog(parent, title);
  dialog.setFileMode(QFileDialog::Directory);
  dialog.setOptions(QFileDialog::DontUseNativeDialog | QFileDialog::ShowDirsOnly);
  for (const auto* name : {"listView", "treeView"})
    if (auto* view = dialog.findChild<QAbstractItemView*>(name))
      view->setSelectionMode(QAbstractItemView::ExtendedSelection);
  return dialog.exec() == QDialog::Accepted ? dialog.selectedFiles() : QStringList();
}

QString pickLibraryFolder(QWidget* parent, const QString& title, const QString& initial, const QString& testRoot) {
#ifdef _WIN32
  QStringList result;
  if (testRoot.isEmpty() && QGuiApplication::platformName() == "windows" &&
      nativeFolders(parent, title, result, false, initial)) return result.value(0);
#endif
  // The single-folder fallback must not persist QFileDialog state in QSettings.
  QDialog dialog(parent);
  dialog.setWindowTitle(title);
  dialog.resize(560, 440);
  auto* layout = new QVBoxLayout(&dialog);
  auto* path = new QLineEdit(initial, &dialog);
  path->setPlaceholderText(QCoreApplication::translate("MainWindow", "Library directory"));
  path->setAccessibleName(path->placeholderText());
  layout->addWidget(path);
  auto* tree = new QTreeView(&dialog);
  tree->setAccessibleName(QCoreApplication::translate("MainWindow", "Folders"));
  auto* model = new QFileSystemModel(tree);
  model->setFilter(QDir::AllDirs | QDir::NoDotAndDotDot | QDir::Drives);
  model->setOption(QFileSystemModel::DontUseCustomDirectoryIcons);
  const auto root = model->setRootPath(testRoot);
  tree->setModel(model);
  if (!testRoot.isEmpty()) tree->setRootIndex(root);
  for (int i = 1; i < model->columnCount(); ++i) tree->hideColumn(i);
  tree->setHeaderHidden(true);
  layout->addWidget(tree);
  QObject::connect(tree->selectionModel(), &QItemSelectionModel::currentChanged, path,
          [path, model](const QModelIndex& index) { path->setText(model->filePath(index)); });
  auto* buttons = new QDialogButtonBox(QDialogButtonBox::Open | QDialogButtonBox::Cancel, &dialog);
  QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
  QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
  layout->addWidget(buttons);
  if (!dialog.exec() || path->text().isEmpty()) return {};
  return QDir::cleanPath(path->text());
}
