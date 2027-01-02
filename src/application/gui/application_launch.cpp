#include "application_launch.hpp"
#include "application_search.hpp"
#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QProcess>
#include <QUrl>
#include <array>
#ifdef Q_OS_WIN
#include <windows.h>
#include <shlwapi.h>
#endif

namespace programs {
bool blocked(QString name) {
  static const QStringList denied = QStringLiteral(
      "exe msi bat cmd ps1 vbs js lnk scr reg url com hta pif wsf cpl msp jar desktop sh py dll "
      "application appref-ms gadget msc msix msixbundle appx appxbundle jse vbe wsh scf sct wsc "
      "ps1xml ps2 psm1 inf ins isp mst bas chm hlp diagcab settingcontent-ms bash zsh run appimage").split(' ');
  const auto parts = name.section('/',-1).section('\\',-1).toLower().split('.');
  for (auto part : parts.mid(1)) {
    part = part.trimmed();
    if (part.isEmpty()) continue;
    if (denied.contains(part)) return true;
#ifdef Q_OS_WIN
    if (AssocIsDangerous(("." + part).toStdWString().c_str())) return true;
#endif
  }
  return name.contains(':') || name.contains(QChar::Null);
}

static Launch inspectFile(const QString& original, const QString& path, am::paths::FileIdentity expected,
                          std::shared_ptr<const am::paths::OpenedFile>& pin) {
  try {
    const auto name = QFileInfo(path).fileName();
    if (blocked(original) || blocked(name) || !QDir::isAbsolutePath(path)) return Launch::blocked;
    auto source = am::paths::open_source(path.toStdU16String(),false);
    if (!source || (*source)->identity() != expected) return Launch::changed;
    pin = *source;
    std::array<std::byte,4> bytes{};
    auto n = (*source)->read_at(0,bytes);
    if (!n || *n != (std::min)(expected.size,std::uint64_t(bytes.size()))) return Launch::changed;
    std::string_view header(reinterpret_cast<const char*>(bytes.data()),*n);
    if (header.starts_with("MZ") || header.starts_with("\x7f" "ELF") || header.starts_with("#!"))
      return Launch::warning;
    return Launch::started;
  } catch (...) { return Launch::failed; }
}

Launch checkFile(const QString& original, const QString& path, am::paths::FileIdentity expected) {
  std::shared_ptr<const am::paths::OpenedFile> pin;
  return inspectFile(original,path,expected,pin);
}

Launch launch(const QString& program, const QString& original, const QString& path,
              am::paths::FileIdentity expected, bool warned, const SystemOpen& system) {
  try {
    std::shared_ptr<const am::paths::OpenedFile> pin;
    const auto checked = inspectFile(original,path,expected,pin);
    if (checked == Launch::warning) {
      if (program.isEmpty()) return Launch::blocked;
      if (!warned) return Launch::warning;
    } else if (checked != Launch::started) return checked;
    if (!program.isEmpty() && !executable(program)) return Launch::missing;
    const auto name = QFileInfo(path).fileName();
    if (program.isEmpty()) {
      if (name.lastIndexOf('.') <= 0 || name.endsWith('.') || name != name.trimmed()) return Launch::blocked;
      const bool ok = system ? system(path) : QDesktopServices::openUrl(QUrl::fromLocalFile(path));
      return ok ? Launch::started : Launch::failed;
    }
    const auto target = QDir::toNativeSeparators(path);
    const bool ok = QProcess::startDetached(program,{target},QFileInfo(program).absolutePath());
    return ok ? Launch::started : Launch::failed;
  } catch (...) { return Launch::failed; }
}
}  // namespace programs
