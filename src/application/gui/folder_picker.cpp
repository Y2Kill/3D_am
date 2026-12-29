#include "folder_picker.hpp"
#include <QAbstractItemView>
#include <QDir>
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
bool nativeFolders(QWidget* parent, const QString& title, QStringList& result) {
  ComPtr<IFileOpenDialog> dialog;
  FILEOPENDIALOGOPTIONS options = 0;
  if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog))) ||
      FAILED(dialog->GetOptions(&options)) ||
      FAILED(dialog->SetOptions(options | FOS_PICKFOLDERS | FOS_ALLOWMULTISELECT | FOS_FORCEFILESYSTEM |
                                FOS_PATHMUSTEXIST | FOS_NOCHANGEDIR)))
    return false;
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
  if (QGuiApplication::platformName() == "windows" && nativeFolders(parent, title, result)) return result;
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
