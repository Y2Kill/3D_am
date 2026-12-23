#pragma once

#include "am/application/user_config.hpp"
#include <QMap>
#include <QTranslator>

QString guiMessage(const std::string& id, const QMap<QString, QString>& values = {});
QString guiMessage(const am::Error& error);

// Keys are file tags. True means the external catalog takes precedence.
QMap<QString, bool> languages(const am::application::ConfigLocation& location, bool safe);

// Construct before any window, keep the backing bytes alive until Qt is done.
struct WindowOptions;
class GuiTranslations {
 public:
  explicit GuiTranslations(WindowOptions& options);
  bool loaded = false;
 private:
  QByteArray applicationBytes, baseBytes;
  QTranslator english, base, application;
};
