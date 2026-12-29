#pragma once
class QWidget;

// Shows the window even if it is minimized, then brings it to the front.
void bringForward(QWidget* window);
// Windows gives an owned window no taskbar button, and minimizing leaves only a title stub on the desktop.
void showInTaskbar(QWidget* window);
