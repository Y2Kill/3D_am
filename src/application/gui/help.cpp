#include "window_rules.hpp"
#include "help.hpp"
#include "separate_window.hpp"
#include "palette.hpp"
#include "window.hpp"
#include "catalog.hpp"
#include "job_center.hpp"

#include <QAction>
#include <QApplication>
#include <QCloseEvent>
#include <QDesktopServices>
#include <QDialog>
#include <QDirIterator>
#include <QKeySequenceEdit>
#include <QLineEdit>
#include <QToolButton>
#include <QPlainTextEdit>
#include <QAbstractSpinBox>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QFocusEvent>
#include <QScrollArea>
#include <QRegularExpression>
#include <QScrollBar>
#include <QSplitter>
#include <QStackedWidget>
#include <QTextBlock>
#include <QTextBrowser>
#include <QVBoxLayout>
#include <algorithm>

namespace {
constexpr auto markdown = QTextDocument::MarkdownFeatures(QTextDocument::MarkdownDialectGitHub) | QTextDocument::MarkdownNoHTML;

QString relativeTo(const QString& page, const QUrl& link) {
  if (!link.isRelative() || !link.authority().isEmpty() || link.hasQuery() ||
      link.path().startsWith('/') || link.path().contains('\\')) return {};
  if (link.path().isEmpty()) return page;
  return QDir::cleanPath(page.left(page.lastIndexOf('/') + 1) + link.path());
}

bool external(const QUrl& link) {
  return link.isValid() && !link.host().isEmpty() && (link.scheme() == "http" || link.scheme() == "https");
}

// Never fall back to QTextDocument's local file loader, even for a missing image.
class GuideDocument final : public QTextDocument {
public:
  using QTextDocument::QTextDocument;
  QString page;
  QHash<QString, QImage> images;
protected:
  QVariant loadResource(int type, const QUrl& url) override {
    if (type != ImageResource) return {};
    const auto found = images.constFind(relativeTo(page, url));
    if (found != images.cend()) return found.value();
    QImage blank(1, 1, QImage::Format_ARGB32);
    blank.fill(Qt::transparent);
    return blank;
  }
};

QString headingId(QString text) {
  static const QRegularExpression punctuation(R"([^\p{L}\p{N}_ -])");
  return text.toLower().remove(punctuation).replace(' ', '-');
}

void formatPage(QTextDocument* doc, const QPalette& palette) {
  QSet<QString> names;
  for (auto block = doc->begin(); block.isValid(); block = block.next()) {
    if (block.blockFormat().headingLevel()) {
      const auto base = headingId(block.text());
      auto id = base;
      for (int n = 1; names.contains(id); ++n) id = base + "-" + QString::number(n);
      names.insert(id);
      QTextCursor heading(block);
      heading.movePosition(QTextCursor::NextCharacter, QTextCursor::KeepAnchor);
      QTextCharFormat anchor;
      anchor.setAnchor(true);
      anchor.setAnchorNames({id});
      heading.mergeCharFormat(anchor);
    }
    for (auto it = block.begin(); !it.atEnd(); ++it) {
      const auto fragment = it.fragment();
      const auto style = fragment.charFormat();
      if (!style.isImageFormat() && style.anchorHref().isEmpty()) continue;
      QTextCursor cursor(doc);
      cursor.setPosition(fragment.position());
      cursor.setPosition(fragment.position() + fragment.length(), QTextCursor::KeepAnchor);
      if (style.isImageFormat()) {
        auto image = style.toImageFormat();
        image.setMaximumWidth(QTextLength(QTextLength::PercentageLength, 100));
        cursor.setCharFormat(image);
      } else {
        QTextCharFormat link;
        link.setForeground(palette.link());
        link.setFontUnderline(true);
        if (external(QUrl(style.anchorHref()))) link.setToolTip(style.anchorHref().toHtmlEscaped());
        cursor.mergeCharFormat(link);
      }
    }
  }
}

}  // namespace

QString helpTopic(QWidget* focus) {
  for (auto* widget = focus; widget; widget = widget->parentWidget()) {
    auto name = widget->objectName();
    if (name == "modelAxisMenu" || name == "saveOrientation") name = "modelUp";
    if (name == "cancelFileDrag") name = "fileList";
    if (name == "copyBanner" || name == "copyOptions") name = "copyMenu";
    if (name.startsWith("input-license.") || name.startsWith("row-license.") || name.startsWith("fill-license."))
      name = "editorSection-authors";
    else if (name.startsWith("row-field-") || name.startsWith("input-field-") || name.startsWith("fill-field-"))
      name = "editorSection-fields";
    else if (name == "input-tags" || name == "input-categories" || name == "editorSection-classification")
      name = "classificationEditor";
    else if (name.startsWith("fill-")) name = "section-missing";
    else if (name.startsWith("row-") || name.startsWith("input-")) {
      if (name != "row-tags" && name != "row-categories" && focus->window()->objectName() != "detailsWindow")
        name = "row-title";
    }
    if (name == "settingsDialog") {
      const auto* pages = widget->findChild<QStackedWidget*>();
      if (pages && pages->currentWidget()) name = static_cast<QScrollArea*>(pages->currentWidget())->widget()->objectName();
    }
    for (const auto& entry : helpTopics)
      if (name == entry.place) return entry.target;
    if (widget->isWindow()) break;
  }
  return "gui/index.md";
}

HelpWindow::Guide HelpWindow::readGuide(const QString& root, const QString& language) {
  Guide result;
  QHash<QString, Page> pages;
  QStringList order;
  QHash<QString, QString> sections;
  // Logical names stay relative to the English root for F1, search and history.
  // Read only the requested language and the English fallback.
  QMap<QString, QString> files;
  const auto collect = [&](const QString& base) {
    const QFileInfo gui(base + "/gui");
    if (!gui.isDir() || gui.isSymLink() || gui.isJunction()) return;
    QDirIterator entries(gui.filePath(), {"*.md", "*.png"}, QDir::Files | QDir::NoSymLinks,
                         QDirIterator::Subdirectories);
    while (entries.hasNext()) {
      const auto path = entries.next();
      files.insert(QDir(base).relativeFilePath(path), path);
    }
  };
  collect(root);
  const QFileInfo cli(root + "/cli.md");
  if (!cli.isSymLink() && cli.isFile()) files.insert("cli.md", cli.filePath());
  if (language != "en") {
    const QFileInfo local(root + "/" + language);
    if (local.isDir() && !local.isSymLink() && !local.isJunction()) collect(local.filePath());
  }
  for (auto entry = files.cbegin(); entry != files.cend(); ++entry) {
    const auto& name = entry.key();
    const auto& path = entry.value();
    if (name.endsWith(".png")) {
      QImage image(path, "PNG");
      if (!image.isNull()) result.images.insert(name, image);
      continue;
    }
    if (name == "build-gui.md" || name.endsWith("README.md")) continue;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) continue;
    const auto source = QString::fromUtf8(file.readAll());
    GuideDocument doc;
    doc.setMarkdown(source, markdown);
    pages.insert(name, {name, doc.begin().text(), source, doc.toPlainText().simplified(), {}});
    if (name != "gui/index.md") continue;
    order << name;
    QString section;
    for (auto block = doc.begin(); block.isValid(); block = block.next()) {
      if (block.blockFormat().headingLevel() == 2) section = block.text();
      for (auto it = block.begin(); !it.atEnd(); ++it) {
        const auto href = it.fragment().charFormat().anchorHref();
        if (href.isEmpty()) continue;
        const auto target = relativeTo(name, QUrl(href));
        if (!order.contains(target)) {
          order << target;
          sections.insert(target, section);
        }
      }
    }
  }
  auto remaining = pages.keys();
  remaining.sort();
  for (const auto& path : remaining)
    if (!order.contains(path)) order << path;
  for (const auto& path : order) {
    if (!pages.contains(path)) continue;
    auto page = pages.take(path);
    page.section = sections.value(path);
    result.pages.append(page);
  }
  return result;
}

HelpWindow::HelpWindow(QWidget* parent, const QString& language) : QWidget(parent, Qt::Window) {
  setWindowTitle(tr("Help"));
  resize(980, 680);
  auto* layout = new QVBoxLayout(this);
  rules::applySpacing(layout);
  auto* row = new QHBoxLayout;
  back = new QPushButton(tr("Back"));
  forward = new QPushButton(tr("Forward"));
  back->setEnabled(false);
  forward->setEnabled(false);
  search = new QLineEdit;
  search->setPlaceholderText(tr("Search all pages"));
  search->setAccessibleName(search->placeholderText());
  search->setClearButtonEnabled(true);
  if (auto* clearButton = search->findChild<QToolButton*>()) clearButton->setAccessibleName(tr("Clear search"));
  row->addWidget(back);
  row->addWidget(forward);
  row->addWidget(search, 1);
  layout->addLayout(row);
  auto* split = new QSplitter;
  contents = new QListWidget;
  contents->setAccessibleName(tr("Contents and search results"));
  contents->setWordWrap(true);
  contents->setSpacing(2);
  browser = new QTextBrowser;
  browser->setAccessibleName(tr("Help page"));
  browser->setOpenLinks(false);
  browser->setOpenExternalLinks(false);
  browser->setPlainText(tr("Loading help…"));
  contents->setMinimumWidth(contents->fontMetrics().horizontalAdvance(tr("Contents")) + 2 * rules::margin);
  browser->setMinimumWidth(rules::questionWidth / 2);
  browser->setMinimumHeight(browser->fontMetrics().height() * 10);
  split->setChildrenCollapsible(false);
  split->addWidget(contents);
  split->addWidget(browser);
  split->setStretchFactor(1, 1);
  layout->addWidget(split, 1);
  connect(back, &QPushButton::clicked, this, [this] { display(position - 1); });
  connect(forward, &QPushButton::clicked, this, [this] { display(position + 1); });
  connect(search, &QLineEdit::textChanged, this, &HelpWindow::filter);
  const auto open = [this](QListWidgetItem* item) {
    if (!item || !item->data(Qt::UserRole).isValid()) return;
    visit(item->data(Qt::UserRole).toString());
    if (!search->text().trimmed().isEmpty()) browser->find(search->text().trimmed());
  };
  connect(contents, &QListWidget::itemClicked, this, open);
  connect(contents, &QListWidget::itemActivated, this, open);
  connect(search, &QLineEdit::returnPressed, this, [this, open] { open(contents->item(0)); });
  connect(browser, &QTextBrowser::anchorClicked, this, [this](const QUrl& link) {
    if (external(link)) {
      QDesktopServices::openUrl(link);
      return;
    }
    auto path = relativeTo(location().section('#', 0, 0), link);
    if (path.isEmpty()) return;
    if (link.hasFragment()) path += "#" + link.fragment();
    visit(path);
  });
  auto root = QCoreApplication::applicationDirPath() + "/help";
#ifdef AM_HELP_TESTING
  root = qEnvironmentVariable("AM_GUI_HELP_TEST_ROOT", root);
#endif
  worker.start([this, root, language] {
    auto loaded = readGuide(root, language);
    QMetaObject::invokeMethod(this, [this, loaded = std::move(loaded)] {
      guide = loaded;
      if (guide.pages.isEmpty()) {
        browser->setPlainText(tr("Help is unavailable."));
        return;
      }
      filter();
      visit(pending);
    }, Qt::QueuedConnection);
  });
}

void HelpWindow::filter() {
  contents->clear();
  const auto term = search->text().trimmed();
  const auto count = guide.pages.size();
  QString section;
  for (qsizetype i = 0; i < count; ++i) {
    const auto& page = guide.pages.at(i);
    if (term.isEmpty() && !page.section.isEmpty() && page.section != section) {
      section = page.section;
      auto* heading = new QListWidgetItem(section, contents);
      heading->setFlags(Qt::ItemIsEnabled);
      auto font = contents->font();
      font.setBold(true);
      heading->setFont(font);
    }
    auto label = page.title;
    if (!term.isEmpty()) {
      const auto at = page.text.indexOf(term, 0, Qt::CaseInsensitive);
      if (at < 0) continue;
      const auto begin = std::max<qsizetype>(0, at - 32);
      auto excerpt = page.text.mid(begin, term.size() + 72);
      if (begin + excerpt.size() < page.text.size()) excerpt += "…";
      label += (begin ? "\n…" : "\n") + excerpt;
    }
    auto* item = new QListWidgetItem(label, contents);
    item->setData(Qt::UserRole, page.path);
    if (page.path == location().section('#', 0, 0)) contents->setCurrentItem(item);
  }
  if (!contents->count() && !term.isEmpty()) {
    auto* empty = new QListWidgetItem(tr("No matching pages"), contents);
    empty->setFlags(Qt::NoItemFlags);
  }
}

void HelpWindow::visit(const QString& target) {
  if (guide.pages.isEmpty()) {
    pending = target;
    return;
  }
  const auto path = target.section('#', 0, 0);
  if (std::ranges::none_of(guide.pages, [&](const Page& p) { return p.path == path; })) return;
  if (location() != target) {
    history.resize(position + 1);
    history.append({target});
    display(position + 1);
  } else {
    history[position].scroll = -1;
    display(position);
  }
}

void HelpWindow::display(int index) {
  if (position >= 0 && position != index) history[position].scroll = browser->verticalScrollBar()->value();
  position = index;
  back->setEnabled(index > 0);
  forward->setEnabled(index + 1 < history.size());
  const auto path = location().section('#', 0, 0);
  const auto page = std::ranges::find(guide.pages, path, &Page::path);
  auto* doc = new GuideDocument(browser);
  doc->page = path;
  doc->images = guide.images;
  doc->setDefaultFont(browser->font());
  doc->setDocumentMargin(16);
  doc->setMarkdown(page->markdown, markdown);
  // Qt's generated dark palette can retain the light theme's blue links.
  auto colors = palette();
  const auto base = colors.base().color();
  auto link = colors.link().color();
  if (contrastRatio(base, link) < 4.5) {
    link = relativeLuminance(base) < relativeLuminance(colors.text().color()) ? link.lighter(160) : link.darker(160);
    colors.setColor(QPalette::Link, contrastRatio(base, link) >= 4.5 ? link : colors.text().color());
  }
  browser->setPalette(colors);
  formatPage(doc, colors);
  browser->setDocument(doc);
  const auto scroll = history[index].scroll;
  if (scroll >= 0) browser->verticalScrollBar()->setValue(scroll);
  else {
    browser->verticalScrollBar()->setValue(0);
    browser->scrollToAnchor(location().section('#', 1));
  }
  contents->setCurrentRow(-1);
  for (int row = 0; row < contents->count(); ++row)
    if (contents->item(row)->data(Qt::UserRole).toString() == path) contents->setCurrentRow(row);
}

void HelpWindow::changeEvent(QEvent* event) {
  QWidget::changeEvent(event);
  if (event->type() == QEvent::PaletteChange && position >= 0) {
    history[position].scroll = browser->verticalScrollBar()->value();
    display(position);
  }
}

void HelpWindow::closeEvent(QCloseEvent* event) {
  emit closing();
  QWidget::closeEvent(event);
}

void MainWindow::showHelp(const QString& target) {
  if (!help) {
    help = new HelpWindow(this, options.language);
    if (!options.safe && !config.data.help_geometry.empty())
      help->restoreGeometry(QByteArray::fromBase64(QByteArray::fromStdString(config.data.help_geometry)));
    connect(help, &HelpWindow::closing, this, [this] {
      if (options.safe || !config.canSave(File::ui) || config.problems.contains(File::ui)) return;
      config.data.help_geometry = help->saveGeometry().toBase64().toStdString();
      if (!closed) save(File::ui);
    });
  }
  // A modal dialog blocks its siblings. Keep Help usable until the dialog exits.
  if (auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
      dialog && help->parentWidget() != dialog) {
    const auto geometry = help->saveGeometry();
    help->setParent(dialog, Qt::Window);
    help->restoreGeometry(geometry);
    connect(dialog, &QDialog::finished, help, [this] {
      const bool visible = help->isVisible();
      const auto saved = help->saveGeometry();
      help->setParent(this, Qt::Window);
      help->restoreGeometry(saved);
      if (visible) help->show();
    });
  }
  help->visit(target);
  bringForward(help);
}

bool MainWindow::eventFilter(QObject* object, QEvent* event) {
  // Borders between panels belong to the window itself. The cursor may still be an arrow at the press, so
  // compare the panel sizes around the drag. Qt applies the last move after this filter.
  if (object == this && event->type() == QEvent::MouseButtonPress) draggedDocks = dockSizes();
  if (object == this && event->type() == QEvent::MouseButtonRelease && !draggedDocks.isEmpty()) {
    QTimer::singleShot(0, this, [this, before = std::exchange(draggedDocks, {})] {
      const auto now = dockSizes();
      if (before == now) return;
      if (before.back().height() != now.back().height()) jobsWindow->dockDragged();
      // The height of Jobs has its own limit. The other sizes stop following the window.
      if (before.first(before.size() - 1) != now.first(now.size() - 1)) automaticDocks = false;
    });
  }
  if (event->type() == QEvent::FocusIn) {
    const auto reason = static_cast<QFocusEvent*>(event)->reason();
    auto* button = qobject_cast<QAbstractButton*>(object);
    if (button && (reason == Qt::TabFocusReason || reason == Qt::BacktabFocusReason)) {
      auto* hostWindow = button->window();
      while (hostWindow && hostWindow != this) hostWindow = hostWindow->parentWidget();
      if (hostWindow == this) {
        for (auto* p = button->parentWidget(); p && !p->isWindow(); p = p->parentWidget()) {
          if (auto* list = qobject_cast<QAbstractItemView*>(p)) {
            auto index = list->indexAt(button->mapTo(list->viewport(), button->rect().center()));
            if (index.isValid()) list->scrollTo(index);
          }
          if (auto* area = qobject_cast<QScrollArea*>(p)) area->ensureWidgetVisible(button, 1, 1);
        }
      }
    }
  }
  if (event->type() == QEvent::Show || event->type() == QEvent::LayoutRequest || event->type() == QEvent::FontChange) {
    if (auto* widget = qobject_cast<QWidget*>(object); widget && widget->isVisible() &&
        (widget == catalog || widget->isWindow() || qobject_cast<QAbstractItemView*>(widget))) {
      for (auto* parent = widget; parent; parent = parent->parentWidget())
        if (parent == this) { fitContent(widget); break; }
    }
  }
  if (event->type() == QEvent::Show) {
    if (auto* shown = qobject_cast<QWidget*>(object); shown && shown->isWindow() && shown != this)
      for (auto* ancestor = shown->parentWidget(); ancestor; ancestor = ancestor->parentWidget())
        if (ancestor == this) showInTaskbar(shown);
    if (auto* question = qobject_cast<rules::Question*>(object); question && isAncestorOf(question) &&
        (question->objectName() == "merge" || question->objectName() == "trashConfirm" ||
         (question->objectName() == "bulkEdit" && question->parentWidget() != this)))
      recordMessage(question->text(), am::log::Level::warning);
    auto* box = qobject_cast<QMessageBox*>(object);
    if (box && isAncestorOf(box) && (box->icon() == QMessageBox::Warning || box->icon() == QMessageBox::Critical))
      recordMessage(box->text(), box->icon() == QMessageBox::Warning ? am::log::Level::warning : am::log::Level::error);
  }
  if (event->type() != QEvent::ShortcutOverride && event->type() != QEvent::KeyPress) return false;
  auto* key = static_cast<QKeyEvent*>(event);
  if (event->type() == QEvent::ShortcutOverride && key->key() == Qt::Key_Delete &&
      (qobject_cast<QLineEdit*>(object) || qobject_cast<QTextEdit*>(object) ||
       qobject_cast<QPlainTextEdit*>(object) || qobject_cast<QAbstractSpinBox*>(object))) {
    event->accept();
    return true;
  }
  if (key->key() != Qt::Key_F1 || key->modifiers() || !loaded ||
      actions.at("help.guide")->shortcut() != QKeySequence(Qt::Key_F1)) return false;
  auto* focus = qobject_cast<QWidget*>(object);
  if (!focus) return false;
  for (auto* w = focus; w != this; w = w->parentWidget())
    if (!w || w == help || qobject_cast<QKeySequenceEdit*>(w)) return false;
  // Distinguish F1 from the menu command even inside modal dialogs and floating windows.
  event->accept();
  if (event->type() == QEvent::KeyPress && !key->isAutoRepeat()) {
    const auto target = helpTopic(focus);
    if (auto* menu = qobject_cast<QMenu*>(focus)) menu->close();
    showHelp(target);
  }
  return true;
}
