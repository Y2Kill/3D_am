#include "window_rules.hpp"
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
class CreationDialog final : public QDialog {
 public:
  using QDialog::QDialog;
  void reject() override { if (isEnabled()) QDialog::reject(); }
};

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
  auto* dialog = new CreationDialog(this);
  dialog->setObjectName("newLibraryDialog");
  dialog->setAttribute(Qt::WA_DeleteOnClose);
  dialog->setWindowTitle(tr("New Library"));
  auto* layout = new QVBoxLayout(dialog);
  rules::applySpacing(layout);
  auto* form = new QFormLayout;
  rules::applySpacing(form, 0);
  auto* hint = new QLabel(tr("Choose an empty folder, or type a new one. It will be created."), dialog);
  hint->setWordWrap(true);
  auto* name = new QLineEdit(dialog);
  name->setObjectName("newLibraryName");
  form->addRow(tr("&Name"), name);
  auto* path = new QLineEdit(dialog);
  path->setObjectName("newLibraryPath");
  path->setAccessibleName(tr("Library folder"));
  auto* fields = new QHBoxLayout;
  fields->addWidget(path, 1);
  rules::displayPath(path);
  auto* browse = new QPushButton(tr("&Browse…"), dialog);
  browse->setAutoDefault(false);
  fields->addWidget(browse);
  form->addRow(tr("Folder"), fields);
  form->addRow(QString(), hint);
  layout->addLayout(form);
  connect(browse, &QPushButton::clicked, dialog, [dialog, path] {
    auto selected = QFileDialog::getExistingDirectory(dialog, tr("Choose an empty folder"), path->text());
    if (!selected.isEmpty()) path->setText(selected);
  });
  auto* status = new QLabel(dialog);
  status->setObjectName("newLibraryStatus");
  status->setTextFormat(Qt::PlainText);
  status->setWordWrap(true);
  layout->addWidget(status);
  auto* buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, dialog);
  auto* create = buttons->addButton(tr("Create Library"), QDialogButtonBox::AcceptRole);
  create->setObjectName("createLibrary");
  create->setDefault(true);
  layout->addWidget(buttons);
  const auto validate = [create, path, name, status, dialog] {
    const bool absolute = QDir::isAbsolutePath(path->text());
    status->setText(!path->text().isEmpty() && !absolute ? tr("Enter an absolute folder path.") : QString{});
    status->setVisible(!status->text().isEmpty());
    rules::sizeToContents(*dialog);
    create->setEnabled(!name->text().trimmed().isEmpty() && absolute);
  };
  connect(name, &QLineEdit::textChanged, dialog, validate);
  connect(path, &QLineEdit::textChanged, dialog, validate);
  validate();
  connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
  connect(buttons, &QDialogButtonBox::accepted, dialog, [this, dialog, name, path, status] {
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
  });
  rules::sizeToContents(*dialog);
  name->setFocus();
  dialog->open();
}
