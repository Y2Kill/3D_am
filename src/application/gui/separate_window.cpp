#include "separate_window.hpp"
#include <QGuiApplication>
#include <QWidget>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

void bringForward(QWidget* window) {
  window->setWindowState(window->windowState() & ~Qt::WindowMinimized);
  window->show();
  window->raise();
  window->activateWindow();
}

void showInTaskbar(QWidget* window) {
#ifdef _WIN32
  if (QGuiApplication::platformName() != "windows" || !window->isWindow() || !window->parentWidget() ||
      !(window->windowFlags() & Qt::WindowMinimizeButtonHint))
    return;
  const auto handle = reinterpret_cast<HWND>(window->winId());
  const auto style = GetWindowLongPtrW(handle, GWL_EXSTYLE);
  if (!(style & WS_EX_APPWINDOW)) SetWindowLongPtrW(handle, GWL_EXSTYLE, style | WS_EX_APPWINDOW);
#else
  Q_UNUSED(window);
#endif
}
