#pragma once
#include <QStringList>

class QWidget;

// Several folders from one dialog. QFileDialog::getExistingDirectory returns only one.
QStringList pickFolders(QWidget* parent, const QString& title);
