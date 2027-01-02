#pragma once
#include "am/foundation/paths.hpp"
#include <QString>
#include <functional>

namespace programs {
using SystemOpen = std::function<bool(const QString&)>;
enum class Launch { started, blocked, warning, missing, changed, failed };
bool blocked(QString name);
Launch checkFile(const QString& original, const QString& path, am::paths::FileIdentity expected);
// Absolute path to the main file returned by copies::open. Empty program means the OS handler.
Launch launch(const QString& program, const QString& original, const QString& path,
              am::paths::FileIdentity expected, bool warned, const SystemOpen& = {});
}  // namespace programs
