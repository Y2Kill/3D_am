#include "edit_form.hpp"
#include "am/foundation/paths.hpp"
#include <QTimer>
#include <QSignalBlocker>
#include <QApplication>
#include "window.hpp"
#include "translations.hpp"
#include "am/application/library_service.hpp"
#include "am/storage/repository/repository.hpp"
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QVBoxLayout>

namespace {
namespace fs = std::filesystem;
QString checkFolder(const fs::path& folder) {
  using namespace am;
  std::error_code ec;
  const auto unavailable = guiMessage("am.library.io_error");
  const auto canonical = fs::weakly_canonical(folder, ec);
  if (ec || canonical.empty()) return unavailable;
  const bool exists = fs::exists(canonical, ec);
  if (ec) return unavailable;
  if (exists && (!fs::is_directory(canonical, ec) || !fs::is_empty(canonical, ec)))
    return ec ? unavailable : guiMessage("am.library.not_empty");
  const auto volume = exists ? canonical : canonical.parent_path();
  if (!fs::is_directory(volume, ec)) return guiMessage("am.library.parent_missing");
  for (auto parent = canonical.parent_path(); !parent.empty(); parent = parent.parent_path()) {
    if (fs::exists(parent / "am-library.toml", ec))
      return MainWindow::tr("Choose a folder outside the existing library.");
    if (ec) return unavailable;
    if (parent == parent.root_path()) break;
  }
  const auto storage = repository::detect_storage_capabilities(volume);
  if (!storage) return guiMessage(storage.error());
  if (storage->mode != repository::StorageMode::full || !storage->locks_reliable.value_or(false))
    return MainWindow::tr("This drive does not support reliable library writes. Choose a different drive.");
  return {};
}
}  // namespace

void MainWindow::newLibrary() {
  auto* dialog = new rules::Form(this, "newLibraryDialog", tr("New Library"), tr("Create Library"));
  dialog->setAttribute(Qt::WA_DeleteOnClose);
  auto* form = dialog->rows;
  form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
  auto* name = dialog->input("newLibraryName", tr("&Name"));
  auto* path = new QLineEdit(dialog);
  path->setObjectName("newLibraryPath");
  path->setAccessibleName(tr("Library folder"));
  auto* fields = new QHBoxLayout;
  fields->addWidget(path, 1);
  rules::displayPath(path);
  auto* browse = new QPushButton(tr("&Browse…"), dialog);
  browse->setObjectName("browseLibrary");
  browse->setAutoDefault(false);
  fields->addWidget(browse);
  form->addRow(tr("Folder"), fields);
  auto* status = dialog->error;
  status->setObjectName("newLibraryStatus");
  auto* create = dialog->submit;
  create->setObjectName("createLibrary");
  auto* validationTimer = new QTimer(dialog);
  validationTimer->setSingleShot(true);
  auto validate = [=] {
    validationTimer->stop();
    dialog->setProperty("generation", dialog->property("generation").toInt() + 1);
    create->setEnabled(false);
    const auto base = path->property("picked").toString();
    if (!base.isEmpty()) {
      const QSignalBlocker block(path);
      path->setText(base);
    }
    const bool absolute = QDir::isAbsolutePath(path->text());
    status->setText(path->text().isEmpty() ? tr("Choose a folder or enter a new path.") :
                    absolute ? tr("Checking folder…") : tr("Enter an absolute folder path."));
    status->show();
    rules::sizeToContents(*dialog);
    if (absolute) validationTimer->start(150);  // Debounce hypothesis for typed paths.
  };
  connect(validationTimer, &QTimer::timeout, dialog, [=, this] {
    const int generation = dialog->property("generation").toInt();
    const auto input = path->text();
    auto title = name->text().trimmed();
    const bool picked = !path->property("picked").toString().isEmpty();
    libraryWorker.start([=, guard = QPointer<rules::Form>(dialog)] {
      fs::path root(QDir::cleanPath(QDir::fromNativeSeparators(input)).toStdU16String());
      std::error_code ec;
      QString reason;
      if (picked && fs::is_directory(root, ec) && !fs::is_empty(root, ec) && !ec) {
        if (title.isEmpty()) reason = MainWindow::tr("Enter a name for the new subfolder.");
        else {
          auto part = title;
          part.replace('/', '_').replace('\\', '_');
          auto leaf = am::paths::sanitized_components(part.toStdString()).front();
          root /= QString::fromStdString(leaf).toStdU16String();
        }
      }
      if (reason.isEmpty()) reason = checkFolder(root);
      const bool exists = fs::exists(root, ec);
      const auto target = QDir::toNativeSeparators(QString::fromStdU16String(root.u16string()));
      QMetaObject::invokeMethod(qApp, [=] {
        if (!guard || guard->property("generation").toInt() != generation) return;
        if (picked) {
          const QSignalBlocker block(path);
          path->setText(target);
        }
        status->setText(!reason.isEmpty() ? reason : exists ? MainWindow::tr("The empty folder will be used.") :
                        MainWindow::tr("A new folder will be created."));
        create->setEnabled(reason.isEmpty() && !title.isEmpty());
        rules::sizeToContents(*guard);
      });
    });
  });
  connect(name, &QLineEdit::textChanged, dialog, validate);
  connect(path, &QLineEdit::textChanged, dialog, [=] { path->setProperty("picked", {}); validate(); });
  connect(browse, &QPushButton::clicked, dialog, [=] {
    auto selected = QFileDialog::getExistingDirectory(dialog, tr("Choose Folder"), path->text());
    if (selected.isEmpty()) return;
    path->setProperty("picked", QDir::toNativeSeparators(selected));
    validate();
  });
  validate();
  dialog->validate = [this, dialog, name, path, status] {
    if (!dialog->submit->isEnabled()) return;
    auto folder = QDir::cleanPath(QDir::fromNativeSeparators(path->text()));
    status->setText(tr("Creating library…"));
    status->show();
    rules::sizeToContents(*dialog);
    dialog->setEnabled(false);
    libraryWorker.start([this, dialog, folder, status, title = name->text().trimmed()] {
      const fs::path root(folder.toStdU16String());
      auto error = checkFolder(root);
      if (error.isEmpty()) {
        const auto result = app::init_library(root, title.toStdString());
        if (!result) error = guiMessage(result.error());
      }
      QMetaObject::invokeMethod(dialog, [this, dialog, folder, status, error] {
        dialog->setEnabled(true);
        if (!error.isEmpty()) {
          status->setText(error);
          rules::sizeToContents(*dialog);
          return;
        }
        dialog->accept();
        openLibrary(folder);
      });
    });
  };
  rules::sizeToContents(*dialog);
  name->setFocus();
  dialog->open();
}
