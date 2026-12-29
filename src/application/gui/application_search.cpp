#include "application_search.hpp"
#include "am/domain/file_types.hpp"
#include "am/application/user_config.hpp"
#include <QDir>
#include <QFileInfo>
#include <QScopeGuard>
#ifdef Q_OS_WIN
#include <windows.h>
#include <shobjidl.h>
#endif

namespace programs {
namespace {
struct Known {
  QString title, folder, binary;
  QStringList types;
};
const Known known[] = {
    {"Lychee Slicer","LycheeSlicer","LycheeSlicer.exe",{"lys","stl","obj"}},
    {"Lychee Slicer","Lychee","LycheeSlicer.exe",{"lys","stl","obj"}},
    {"PrusaSlicer","Prusa3D/PrusaSlicer","prusa-slicer.exe",{"stl","3mf","obj"}},
    {"OrcaSlicer","OrcaSlicer","orca-slicer.exe",{"stl","3mf","obj"}},
    {"Bambu Studio","Bambu Studio","bambu-studio.exe",{"stl","3mf","obj"}},
    {"MeshLab","VCG/MeshLab","meshlab.exe",{"stl","obj","ply"}},
    {"paint.net","paint.net","paintdotnet.exe",{"png","jpeg","bmp","tiff"}},
    {"CHITUBOX Basic","CHITUBOX Basic*","CHITUBOX_Basic.exe",{"chitubox","stl","obj"}},
    {"CHITUBOX","CHITUBOX*","CHITUBOX.exe",{"stl","obj"}},
    {"UltiMaker Cura","UltiMaker Cura *","UltiMaker-Cura.exe",{"stl","3mf","obj"}},
    {"Blender","Blender Foundation/Blender*","blender.exe",{"blend"}},
    {"FreeCAD","FreeCAD*","bin/FreeCAD.exe",{"step","stl","obj"}}};

#ifdef Q_OS_WIN
QStringList handlers(QString extension, std::stop_token token) {
  QStringList paths;
  IEnumAssocHandlers* items = nullptr;
  if (FAILED(SHAssocEnumHandlers(extension.toStdWString().c_str(), ASSOC_FILTER_RECOMMENDED, &items)) || !items)
    return paths;
  auto release = qScopeGuard([&] { items->Release(); });
  IAssocHandler* item = nullptr;
  while (!token.stop_requested() && items->Next(1,&item,nullptr) == S_OK && item) {
    PWSTR name = nullptr;
    if (SUCCEEDED(item->GetName(&name)) && name) paths << QString::fromWCharArray(name);
    CoTaskMemFree(name);
    item->Release();
  }
  return paths;
}

QStringList registered(QString binary) {
  QStringList paths;
  const auto key = (QStringLiteral("Software\\Microsoft\\Windows\\CurrentVersion\\App Paths\\") + binary).toStdWString();
  for (auto hive : {HKEY_CURRENT_USER,HKEY_LOCAL_MACHINE}) {
    for (auto view : {RRF_SUBKEY_WOW6464KEY,RRF_SUBKEY_WOW6432KEY}) {
      wchar_t name[32768]{};
      DWORD bytes = sizeof name;
      if (RegGetValueW(hive,key.c_str(),nullptr,view | RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ,
                       nullptr,name,&bytes) == ERROR_SUCCESS) {
        auto path = QString::fromWCharArray(name).trimmed();
        if (path.size() >= 2 && path.startsWith('"') && path.endsWith('"')) path = path.mid(1,path.size()-2);
        paths << path;
      }
    }
  }
  return paths;
}
#endif
}  // namespace

bool executable(const QString& path) {
  if (!QDir::isAbsolutePath(path) || path.contains(QChar::Null)) return false;
#ifdef Q_OS_WIN
  const auto local = QDir::fromNativeSeparators(path);
  if (local.size() < 4 || local.mid(1,2) != ":/" || !local.endsWith(".exe",Qt::CaseInsensitive) ||
      local.mid(2).contains(':') || local.contains('"') || local.contains("/WindowsApps/",Qt::CaseInsensitive) ||
      GetDriveTypeW(local.left(3).replace('/','\\').toStdWString().c_str()) == DRIVE_REMOTE) return false;
#endif
  const QFileInfo info(path);
  return info.isFile() && info.isExecutable();
}

QList<Match> discover(const Sources& sources, QString type, std::stop_token token) {
  QList<Match> result;
  auto offer = [&](QString path, const QStringList& types, const QString& title = {}) {
    path = QDir::cleanPath(QDir::fromNativeSeparators(path));
    if (token.stop_requested() || !executable(path)) return;
    auto it = std::find_if(result.begin(),result.end(),[&](const Match& m) {
#ifdef Q_OS_WIN
      return !m.path.compare(path, Qt::CaseInsensitive);
#else
      return m.path == path;
#endif
    });
    if (it == result.end()) {
      result.append({QFileInfo(path).completeBaseName(),path,{}});
      it = result.end()-1;
    }
    if (!title.isEmpty()) it->name = title;
    for (const auto& key : types)
      if ((type.isEmpty() || key == type) && !it->types.contains(key)) it->types << key;
  };
  auto query = [&](std::string_view extension) {
    if (extension.empty() || token.stop_requested()) return;
    auto key = QString::fromStdString(am::application::application_type(extension));
    if (key == "url" || (!type.isEmpty() && key != type)) return;
    for (const auto& path : sources.handlers("." + QString::fromUtf8(extension.data(),qsizetype(extension.size())),token))
      offer(path,{key});
  };
  for (const auto& entry : am::file_types::registry) {
    query(entry.id);
    for (auto alias : entry.aliases) query(alias);
  }
  if (!type.isEmpty() && !am::file_types::lookup(type.toStdString())) query(type.toStdString());
  for (const auto& row : known) {
    if (token.stop_requested()) return {};
    if (!type.isEmpty() && !row.types.contains(type)) continue;
    for (const auto& path : sources.registered(QFileInfo(row.binary).fileName())) offer(path,row.types,row.title);
  }
  for (const auto& root : sources.roots) {
    for (const auto& row : known) {
      if (token.stop_requested()) return {};
      if (!type.isEmpty() && !row.types.contains(type)) continue;
      auto pattern = QDir(root).filePath(row.folder);
      if (!pattern.endsWith('*')) {
        offer(pattern + "/" + row.binary,row.types,row.title);
        continue;
      }
      const QFileInfo folder(pattern);
      for (const auto& child : folder.dir().entryInfoList({folder.fileName()},QDir::Dirs | QDir::NoDotAndDotDot | QDir::NoSymLinks)) {
        if (token.stop_requested()) return {};
        offer(child.filePath() + "/" + row.binary,row.types,row.title);
      }
    }
  }
  if (token.stop_requested()) return {};
  return result;
}

QList<Match> installed(QString type, std::stop_token token) {
#ifdef Q_OS_WIN
  const auto hr = CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
  auto release = qScopeGuard([&] { if (SUCCEEDED(hr)) CoUninitialize(); });
  QStringList roots;
  for (auto name : {"ProgramFiles","ProgramFiles(x86)","LOCALAPPDATA"}) {
    auto root = QDir::fromNativeSeparators(qEnvironmentVariable(name));
    if (QDir::isAbsolutePath(root) && !root.startsWith("//"))
      roots << (qstrcmp(name,"LOCALAPPDATA") == 0 ? root + "/Programs" : root);
  }
  return discover({handlers,registered,roots},type,token);
#else
  Q_UNUSED(type)
  Q_UNUSED(token)
  return {};
#endif
}
}  // namespace programs
