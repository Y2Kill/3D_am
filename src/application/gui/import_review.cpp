#include "icons.hpp"
#include "import_review.hpp"
#include "asset_model.hpp"
#include "import_dialog.hpp"
#include "window.hpp"
#include "catalog.hpp"
#include "job_center.hpp"
#include "am/application/import_service.hpp"
#include "am/services/import/run.hpp"
#include "am/application/window_owner.hpp"
#include "translations.hpp"
#include "am/application/catalog_session.hpp"
#include "window_rules.hpp"
#include <QShortcut>
#include <QFrame>
#include <QProgressBar>
#include <QJsonArray>
#include <QDebug>
#include <QApplication>
#include <QBoxLayout>
#include <QButtonGroup>
#include <QComboBox>
#include <QDir>
#include <QSignalBlocker>
#include <QHeaderView>
#include <QMenu>
#include <QScrollBar>
#include <QTimer>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QSplitter>
#include <QTabWidget>
#include <QTreeWidget>
#include <algorithm>
#include <utility>
#include <charconv>
#include <set>

namespace imp = am::import;
namespace {
using Json = imp::PlanJson;
const std::string& str(const Json& value) { return value.get_ref<const std::string&>(); }
QString text(const std::string& s) { return QString::fromStdString(s); }
QString field(const Json& v, const char* key) { return text(v.value(key, "")); }
QString sizeText(quint64 size) { return dataSizeText(double(size)); }
QString name(const Json& n) {
  const auto path = field(n, "path");
  return path.isEmpty() ? field(n, "name") : path;
}
const std::string& entryKey(const Json& e) {
  return str(e.at(e.contains("node") ? "node" : "archive_entry"));
}
QString nodeId(QTreeWidgetItem* item) { return item ? item->data(0, Qt::UserRole).toString() : QString{}; }
QLabel* label(QWidget* parent) {
  auto* l = new QLabel(parent);
  l->setWordWrap(true);
  l->setTextFormat(Qt::PlainText);
  l->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
  l->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
  return l;
}
QTreeWidget* table(QWidget* parent, const char* id, QString caption, QStringList columns) {
  auto* widget = new QTreeWidget(parent);
  widget->setObjectName(id);
  widget->setAccessibleName(caption);
  widget->setHeaderLabels(columns);
  widget->setAlternatingRowColors(true);
  widget->setUniformRowHeights(true);
  widget->setRootIsDecorated(false);
  widget->header()->setStretchLastSection(false);
  widget->header()->setSectionResizeMode(0, QHeaderView::Stretch);
  widget->setMinimumWidth(0);
  return widget;
}
QPushButton* button(QBoxLayout* layout, QString caption, const char* id) {
  auto* b = new QPushButton(caption);
  b->setObjectName(id);
  b->setAutoDefault(false);
  layout->addWidget(b);
  return b;
}
}  // namespace

void ImportIndex::build(const imp::ImportDraft& draft) {
  const auto& value = draft.inventory().value;
  const auto& sources = value.at("nodes");
  const auto parents = draft.parents();
  nodes.reserve(sources.size() + value.at("archive_entries").size());
  for (std::size_t i = 0; i < sources.size(); ++i) {
    const auto& n = sources[i];
    const auto& id = str(n.at("id"));
    auto& item = nodes[id];
    item.source = &n;
    if (parents[i] != i) item.parent = str(sources.at(parents[i]).at("id"));
    if (n.at("kind") == "directory" || parents[i] == i) folders.push_back(id);
    if (n.at("kind") == "file") {
      item.files = 1;
      const auto size = n.value("size", "");
      std::from_chars(size.data(), size.data() + size.size(), item.bytes);
    }
    if (n.contains("problem")) unreadable << name(n) + " — " + guiMessage(str(n.at("problem").at("message_id")));
  }
  for (auto i = sources.size(); i-- > 0;) {
    const auto& item = nodes.at(str(sources.at(i).at("id")));
    if (item.parent.empty()) continue;
    auto& parent = nodes.at(item.parent);
    parent.bytes += item.bytes;
    parent.files += item.files;
  }
  for (const auto& e : value.at("archive_entries")) nodes[str(e.at("id"))].source = &e;
}

void ImportIndex::lookup(const imp::ImportDraft& draft, const std::filesystem::path& path, std::stop_token stop) {
  std::set<std::string> ids;
  for (const auto& c : draft.inventory().value.at("candidates"))
    for (const auto& m : c.at("matches")) ids.insert(str(m.at("asset_id")));
  library.clear();
  if (ids.empty()) return;
  auto session = am::application::CatalogSession::open(path, {}, stop);
  if (!session || !draft.matched_at() || session->library_id() != draft.matched_at()->library_id) return;
  // Same read-only metadata projection and batch size as Restore.
  std::vector<std::string> keys(ids.begin(), ids.end());
  for (std::size_t i = 0; i < keys.size() && !stop.stop_requested(); i += 500) {
    auto view = session->view({keys.begin() + i, keys.begin() + std::min(keys.size(), i + 500)}, stop);
    if (!view) return;
    for (const auto& row : view->at("rows")) {
      if (!row.contains("revision")) continue;
      const auto& key = str(row.at("asset_id"));
      library[key] = (row.at("title").is_string() && !field(row, "title").isEmpty()
                          ? field(row, "title") : ImportReview::tr("Unknown asset · %1").arg(text(key))) +
                     ImportReview::tr(" · revision %1").arg(row.at("revision").get<qint64>()) +
                     ImportReview::tr("\nModified %1").arg(localTime(field(row, "modified_at")));
    }
  }
}

ImportReview::ImportReview(ImportDialog* parent) : QWidget(parent), dialog(parent) {
  auto* main = new QVBoxLayout(this);
  main->setContentsMargins(0, 0, 0, 0);
  rules::applySpacing(main, 0);
  banner = new QWidget;
  auto* running = new QHBoxLayout(banner);
  rules::applySpacing(running, 0);
  auto* status = new QVBoxLayout;
  running->addLayout(status, 1);
  progress = label(banner);
  progress->setObjectName("importProgress");
  status->addWidget(progress);
  meter = new QProgressBar;
  meter->setAccessibleName(tr("Import progress"));
  meter->setTextVisible(false);
  status->addWidget(meter);
  showJobs = button(running, tr("Open Job Center"), "importJobs");
  main->addWidget(banner);
  banner->hide();
  bar = new QVBoxLayout;
  main->addLayout(bar);
  summary = new QHBoxLayout;
  summary->setSpacing(0);
  bar->addLayout(summary);
  auto* choices = new QButtonGroup(this);
  for (int i = All; i <= Submitted; ++i) {
    stats[i] = new rules::ToggleButton;
    summary->addWidget(stats[i]);
    stats[i]->setObjectName("summary" + QString::number(i));
    stats[i]->setCheckable(true);
    choices->addButton(stats[i], i);
  }
  stats[All]->setChecked(true);
  connect(choices, &QButtonGroup::idClicked, this, [this](int id) {
    filter = static_cast<Filter>(id);
    filterRows();
  });
  total = new QLabel;
  total->setObjectName("importTotal");
  total->setAlignment(Qt::AlignCenter);
  summary->addStretch();
  incomplete = label(this);
  incomplete->setObjectName("incompleteScan");
  auto* alert = new QHBoxLayout;
  main->addLayout(alert);
  alert->addWidget(incomplete, 1);
  more = button(alert, tr("Show Details…"), "scanDetails");
  auto* report = new QPlainTextEdit;
  report->setReadOnly(true);
  report->setObjectName("scanReport");
  report->setAccessibleName(tr("Scan details"));
  report->setMaximumHeight(6 * fontMetrics().height());
  main->addWidget(report);
  report->hide();
  connect(more, &QPushButton::clicked, this, [this, report] {
    report->setPlainText(alerts.join("\n"));
    report->setVisible(report->isHidden());
    more->setText(report->isHidden() ? tr("Show Details…") : tr("Hide Details"));
    if (report->isVisible()) report->setFocus();
  });
  tools = new QHBoxLayout;
  tools->addStretch();
  summary->addLayout(tools);
  skipExact = button(tools, tr("Skip All Exact Duplicates"), "skipExact");
  auto* groupingButton = button(tools, tr("Grouping"), "grouping");
  auto* menu = new QMenu(groupingButton);
  menu->setToolTipsVisible(true);
  groupingButton->setMenu(menu);
  int i = 0;
  for (const auto& caption : {tr("Make This One Asset"), tr("Split into Subfolders"), tr("Merge into Parent")}) {
    groups[i] = menu->addAction(caption, this, [this, i] { regroup(i); });
    ++i;
  }
  undo = button(tools, tr("Undo"), "undoImport");
  reverse = new QAction(tr("Undo"), this);
  connect(reverse, &QAction::triggered, undo, &QPushButton::click);
  auto* split = new QSplitter(this);
  split->setChildrenCollapsible(false);
  main->addWidget(split, 1);
  tree = table(split, "sourceTree", tr("Source tree"), {tr("Asset"), tr("Files"), tr("Size"), tr("Action")});
  tree->setRootIsDecorated(true);
  tree->header()->setSectionsClickable(true);
  auto cycle = [this] {
    order = order == SizeOrder::plan ? SizeOrder::descending :
            order == SizeOrder::descending ? SizeOrder::ascending : SizeOrder::plan;
    sortSources();
  };
  connect(tree->header(), &QHeaderView::sectionClicked, this, [cycle](int column) {
    if (column == 2) cycle();
  });
  tree->setContextMenuPolicy(Qt::CustomContextMenu);
  connect(tree, &QWidget::customContextMenuRequested, this, [this, cycle](QPoint point) {
    auto* menu = new QMenu(tree);
    menu->setAttribute(Qt::WA_DeleteOnClose);
    menu->addAction(order == SizeOrder::plan ? tr("Largest First") :
                    order == SizeOrder::descending ? tr("Smallest First") : tr("Plan Order"), this, cycle);
    menu->addSeparator();
    menu->setToolTipsVisible(true);
    for (auto* action : groups) menu->addAction(action);
    menu->addAction(reverse);
    if (point.isNull()) point = tree->visualItemRect(tree->currentItem()).center();
    menu->popup(tree->viewport()->mapToGlobal(point));
  });
  tree->setIndentation(15);
  tree->header()->setMinimumSectionSize(36);
  tree->setSelectionMode(QAbstractItemView::ExtendedSelection);
  auto* shortcut = new QShortcut(QKeySequence("Shift+F10"), tree);
  shortcut->setContext(Qt::WidgetShortcut);
  connect(shortcut, &QShortcut::activated, this, [this] { emit tree->customContextMenuRequested({}); });
  const auto metrics = tree->fontMetrics();
  tree->setColumnWidth(1, metrics.horizontalAdvance("00000") + 14);
  tree->setColumnWidth(2, metrics.horizontalAdvance("999.99 GB") + 14);
  tree->setColumnWidth(3, metrics.horizontalAdvance(tr("Possible duplicate") + " +99") + 28);
  rules::styleView(tree);
  auto* scroll = new QScrollArea(split);
  scroll->setWidgetResizable(true);
  scroll->setFrameShape(QFrame::NoFrame);
  scroll->setAccessibleName(tr("Selected asset"));
  auto* panel = new QWidget;
  scroll->setWidget(panel);
  auto* form = new QVBoxLayout(panel);
  rules::applySpacing(form, 0);
  title = new QLineEdit(panel);
  title->setObjectName("importTitle");
  title->setAccessibleName(tr("Title"));
  for (auto key : {Qt::Key_Enter, Qt::Key_Return}) {
    auto* commit = new QShortcut(QKeySequence(key), title);
    commit->setContext(Qt::WidgetShortcut);
    connect(commit, &QShortcut::activated, this, &ImportReview::saveTitle);
  }
  form->addWidget(title);
  overview = label(panel);
  overview->setWordWrap(false);
  overview->installEventFilter(this);
  form->addWidget(overview);
  frame = new QFrame;
  frame->setFrameShape(QFrame::StyledPanel);
  frame->setObjectName("importDecision");
  form->addWidget(frame);
  auto* box = new QVBoxLayout(frame);
  box->setAlignment(Qt::AlignTop);
  heading = label(frame);
  heading->setObjectName("decisionHeading");
  auto bold = heading->font();
  bold.setBold(true);
  heading->setFont(bold);
  box->addWidget(heading);
  pending = label(frame);
  box->addWidget(pending);
  encoding = new QComboBox;
  encoding->setAccessibleName(tr("Archive name encoding and examples"));
  encoding->setObjectName("archiveEncoding");
  encoding->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
  box->addWidget(encoding);
  auto* decisions = new QHBoxLayout;
  decisions->setObjectName("answers");
  box->addLayout(decisions);
  confirm = button(decisions, tr("Yes, One Asset"), "confirmBoundary");
  merge = button(decisions, tr("Merge into Parent"), "mergeParent");
  accept = button(decisions, tr("Import"), "acceptImport");
  jump = button(decisions, tr("Show in Contents"), "showEntry");
  omit = button(decisions, tr("Exclude This File"), "omitEntry");
  choose = button(decisions, tr("Use This"), "chooseEncoding");
  job = button(decisions, tr("Open Job Center"), "openImportJob");
  skip = button(decisions, tr("Skip"), "skipImport");
  decisions->addStretch();
  scope = label(frame);
  box->addWidget(scope);
  warning = label(panel);
  form->addWidget(warning);
  tabs = new QTabWidget;
  tabs->setAccessibleName(tr("Selected asset"));
  tabs->setObjectName("importTabs");
  tabs->setMinimumHeight(9 * fontMetrics().height());
  form->addWidget(tabs, 1);
  connect(job, &QPushButton::clicked, this, [this] { showJobs->click(); });
  connect(merge, &QPushButton::clicked, this, [this] { regroup(0, true); });
  connect(jump, &QPushButton::clicked, this, [this] {
    tab(0);
    const auto& key = rows.at(current()).prompt.entry;
    for (int i = 0; i < contents->topLevelItemCount(); ++i)
      if (nodeId(contents->topLevelItem(i)) == text(key)) contents->setCurrentItem(contents->topLevelItem(i));
    contents->setFocus();
  });
  connect(omit, &QPushButton::clicked, this, [this] {
    const auto key = current();
    edit([key, id = rows.at(key).prompt.entry](Draft& d) { return d.set_entry(key, id, imp::EntryEdit::exclude); });
  });
  auto* contentPage = new QWidget;
  auto* content = new QVBoxLayout(contentPage);
  contents = table(contentPage, "importContents", tr("Source files"), {tr("File"), tr("Action")});
  content->addWidget(contents, 1);
  auto* fileButtons = new QHBoxLayout;
  fileButtons->setObjectName("fileButtons");
  content->addLayout(fileButtons);
  include = button(fileButtons, tr("Include"), "includeFile");
  include->setAccessibleName(tr("Include selected file"));
  include->setToolTip(include->accessibleName());
  expand = button(fileButtons, tr("Unpack"), "unpackFile");
  exclude = button(fileButtons, tr("Leave Out"), "excludeFile");
  fileButtons->addStretch();
  contents->setContextMenuPolicy(Qt::CustomContextMenu);
  connect(contents, &QWidget::customContextMenuRequested, this, &ImportReview::contentMenu);
  auto* fileMenu = new QShortcut(QKeySequence("Shift+F10"), contents);
  fileMenu->setContext(Qt::WidgetShortcut);
  connect(fileMenu, &QShortcut::activated, this, [this] { contentMenu({}); });
  contents->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
  tabs->addTab(contentPage, tr("Contents"));
  suggestions = new QPlainTextEdit;
  suggestions->setReadOnly(true);
  suggestions->setAccessibleName(tr("Suggested sources and links"));
  matches = table(this, "importMatches", tr("Library matches"), {tr("Source"), tr("Library asset")});
  matches->header()->setSectionResizeMode(1, QHeaderView::Stretch);
  matches->setUniformRowHeights(false);
  matches->setWordWrap(true);
  matches->setTextElideMode(Qt::ElideNone);
  tabs->addTab(matches, tr("Matches"));
  tabs->addTab(suggestions, tr("Suggestions"));
  split->setSizes({560, 448});
  auto* footer = new QHBoxLayout;
  main->addLayout(footer);
  auto* rescan = button(footer, tr("New Scan…"), "newScan");
  footer->addWidget(total);
  left = label(this);
  left->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
  footer->addWidget(left, 1);
  showImported = button(footer, tr("Show Imported"), "showImported");
  launch = button(footer, {}, "runImport");
  auto* close = button(footer, tr("Close"), "hideImport");
  connect(launch, &QPushButton::clicked, this, &ImportReview::queue);
  connect(showImported, &QPushButton::clicked, this, [this] {
    dialog->hide();
    auto* catalog = dialog->window->catalog;
    catalog->reload();
    catalog->selectIds(imported, false);
    dialog->window->raise();
  });
  auto* jobs = dialog->window->jobsWindow;
  connect(showJobs, &QPushButton::clicked, this, [jobs] { jobs->openCenter(); });
  connect(jobs, &JobCenter::recordsChanged, this, &ImportReview::refreshJobs);
  connect(jobs, &JobCenter::queueFailed, this, [this, jobs](const QString& reason) {
    if (!starting() || jobs->rows.entries.contains(startingRun)) return;
    queueError = reason;
    dialog->report(reason);
    dialog->showActivity();
  });
  connect(close, &QPushButton::clicked, dialog, &QWidget::hide);
  connect(rescan, &QPushButton::clicked, dialog, &ImportDialog::newScan);
  connect(tree, &QTreeWidget::itemSelectionChanged, this, &ImportReview::details);
  connect(tree, &QTreeWidget::currentItemChanged, this, &ImportReview::details);
  connect(tabs, &QTabWidget::currentChanged, this, [this](int i) { preferred = i; files(); });
  connect(contents, &QTreeWidget::currentItemChanged, this, &ImportReview::updateEntry);
  connect(title, &QLineEdit::editingFinished, this, &ImportReview::saveTitle);
  connect(undo, &QPushButton::clicked, this, [this] { edit([](auto& d) { return d.undo(); }, true); });
  connect(confirm, &QPushButton::clicked, this, [this] { decide(true, imp::DraftAction::import); });
  connect(accept, &QPushButton::clicked, this, [this] { decide(false, imp::DraftAction::import); });
  connect(skip, &QPushButton::clicked, this, [this] { decide(false, imp::DraftAction::skip); });
  connect(skipExact, &QPushButton::clicked, this, [this] {
    std::vector<std::string> ids;
    for (const auto& [key, row] : rows) if (row.unresolvedExact) ids.push_back(key);
    undoLabel = skipExact->text();
    edit([ids](auto& d) { return d.set_action(ids, imp::DraftAction::skip); }, false, ids,
         [ids](Answers& a) { a.duplicates.insert(ids.begin(), ids.end()); });
  });
  connect(include, &QPushButton::clicked, this, [this] { entry(imp::EntryEdit::include); });
  connect(exclude, &QPushButton::clicked, this, [this] { entry(imp::EntryEdit::exclude); });
  connect(expand, &QPushButton::clicked, this, [this] { entry(imp::EntryEdit::expand); });
  connect(choose, &QPushButton::clicked, this, [this] {
    const auto option = encoding->currentData().toStringList();
    edit([option](auto& d) { return d.choose_encoding(option.at(0).toStdString(), option.at(1).toStdString()); });
  });
}

QString ImportReview::reason(const imp::BoundaryDetail& d) const {
  using R = imp::BoundaryReason;
  switch (d.reason) {
    case R::own_payload: return tr("Contains a model, project or archive.");
    case R::parts_only: return tr("Models are in parts folders of the same asset.");
    case R::mixed: return tr("Contains its own files and one model subfolder.");
    case R::multiple_archives: return tr("%1 archives have different base names.").arg(d.archive_bases);
    case R::branching: return tr("%1 model folders below this level.").arg(d.child_folders);
    case R::intermediate: return tr("Folder context for the model below.");
    case R::loose: return tr("Loose file among model folders. Confirm its boundary or change the parent folder.");
    case R::outside: return tr("%1 files outside the plan.").arg(d.outside_files);
    case R::manual: return tr("Boundary set by you.");
  }
  return {};
}
void ImportReview::reset(Draft session, ImportIndex projection) {
  draft.emplace(std::move(session));
  index = std::move(projection);
  canUndo = false;
  filter = All;
  order = SizeOrder::plan;
  stats[All]->setChecked(true);
  { QSignalBlocker block(tree); tree->clear(); }
  preferred = -1;
  shown.clear();
  answers = {};
  rebuild();
}
namespace {
class SourceItem final : public QTreeWidgetItem {
 public:
  using QTreeWidgetItem::QTreeWidgetItem;
  int filter = 0;
  bool operator<(const QTreeWidgetItem& other) const override {
    const auto role = treeWidget()->sortColumn() == 2 ? Qt::UserRole : Qt::UserRole + 1;
    return data(2, role).toULongLong() < other.data(2, role).toULongLong();
  }
};
}
void ImportReview::sortSources() {
  const auto direction = order == SizeOrder::descending ? Qt::DescendingOrder : Qt::AscendingOrder;
  tree->sortItems(order == SizeOrder::plan ? 0 : 2, direction);
  tree->header()->setSortIndicatorShown(order != SizeOrder::plan);
}

void ImportReview::indexArchives() {
  archives.clear();
  for (const auto& a : draft->inventory().value.at("archives")) {
    auto key = a.contains("volume_set") ? str(a.at("volumes").at(0).at("node"))
                                       : str(a.at(a.contains("node") ? "node" : "entry"));
    archives.emplace(key, &a);
  }
}
void ImportReview::rebuild() {
  const auto& inventory = draft->inventory();
  const auto& value = inventory.value;
  const auto old = nodeId(tree->currentItem());
  const auto& candidates = value.at("candidates");
  // A decision replaces the candidate snapshot but leaves the source tree intact.
  const bool reuse = !rows.empty() && rows.size() == candidates.size() &&
      std::all_of(candidates.begin(), candidates.end(), [this](const auto& c) { return rows.contains(str(c.at("id"))); });
  QSet<QString> selection;
  for (auto* item : tree->selectedItems()) selection.insert(nodeId(item));
  // Grouping may replace the tree. Keep the place the user was working in.
  QSet<QString> collapsed;
  for (QTreeWidgetItemIterator it(tree, QTreeWidgetItemIterator::HasChildren); *it; ++it)
    if (!(*it)->isExpanded()) collapsed.insert(nodeId(*it));
  const int position = tree->verticalScrollBar()->value();
  if (!reuse) rows.clear();
  indexArchives();
  std::unordered_map<std::string, QString> reasons;
  std::unordered_map<std::string, std::string> base;
  std::size_t outside = 0;
  for (const auto& d : inventory.boundaries) {
    reasons[d.node] = reason(d);
    outside += d.outside_files;
    if (!d.candidate.empty()) base[d.candidate] = d.node;
  }
  std::unordered_map<std::string, QTreeWidgetItem*> items;
  int counts[5]{};
  quint64 bytes = 0;
  questionCount = 0;
  int exactCount = 0;
  {
    QSignalBlocker block(tree);
    if (!reuse) tree->clear();
    auto addNode = [&](const std::string& id) {
      if (items.contains(id)) return items.at(id);
      const auto& n = index.nodes.at(id);
      const auto& info = *n.source;
      auto* item = new SourceItem;
      if (n.parent.empty()) tree->addTopLevelItem(item);
      else items.at(n.parent)->addChild(item);
      items.emplace(id, item);
      item->setData(2, Qt::UserRole + 1, quint64(items.size()));
      item->setText(0, field(info, "name"));
      item->setData(0, Qt::UserRole, text(id));
      item->setToolTip(0, name(info).toHtmlEscaped());
      item->setText(1, QString::number(n.files));
      item->setText(2, sizeText(n.bytes));
      item->setData(2, Qt::UserRole, n.bytes);
      item->setToolTip(3, reasons[id]);
      item->setExpanded(!collapsed.contains(text(id)));
      return static_cast<QTreeWidgetItem*>(item);
    };
    if (!reuse) for (const auto& id : index.folders) addNode(id);
    for (const auto& c : value.at("candidates")) {
      const auto& id = str(c.at("id"));
      auto& row = rows[id];
      row.candidate = &c;
      const auto& dirs = c.at("directories");
      const auto& node = base.contains(id) ? base.at(id) :
          !dirs.empty() ? str(dirs.front()) : entryKey(c.at("entries").front());
      row.node = text(node);
      auto* item = row.item = reuse ? row.item : addNode(node);
      row.exact = row.blocked = false;
      if (!reuse) {
        for (const auto& e : c.at("entries")) {
          if (!e.contains("node")) continue;
          const auto& n = index.nodes.at(entryKey(e));
          row.files += n.files;
          row.bytes += n.bytes;
        }
      }
      bytes += row.bytes;
      for (const auto& m : c.at("matches")) {
        const auto kind = imp::match_kind(c, m);
        row.exact |= kind == imp::MatchKind::duplicate;
        row.blocked |= kind == imp::MatchKind::existing_asset;
      }
      if (c.at("kind") == "ready_asset") {
        const auto& causes = c.at("reasons");
        row.blocked |= !c.contains("asset_id") ||
            std::find(causes.begin(), causes.end(), "ready_asset_exclusion_conflict") != causes.end();
      }
      row.filter = c.at("action") == "skip" ? Skip : c.at("action") == "ask" || row.blocked ? Ask : Ready;
      if (fresh.contains(id)) row.filter = Ask;
      if (submitted.contains(id)) row.filter = Submitted;

      ++counts[All];
      ++counts[row.filter];
      if (reuse) {
        describe(id, row);
        if (row.filter == Ask) questionCount += 1 + row.extra;
        if (row.unresolvedExact) ++exactCount;
        item->setText(0, field(c, "title_hint"));
        continue;
      }
      row.reason = reasons[node];
      if (row.reason.isEmpty())
        row.reason = c.at("kind") == "ready_asset" ? tr("Ready asset with a manifest.") :
          c.at("confidence") == "low" ? tr("Loose file in a context folder.") :
          c.at("confidence") == "medium" ? tr("Model folder at the profile depth.") : tr("One asset for this source.");
      auto font = item->font(0);
      font.setBold(true);
      item->setFont(0, font);
      item->setData(0, Qt::UserRole + 1, text(id));
      item->setText(1, QString::number(row.files));
      item->setText(2, sizeText(row.bytes));
      item->setData(2, Qt::UserRole, row.bytes);
      item->setText(0, field(c, "title_hint"));
      describe(id, row);
      if (row.filter == Ask) questionCount += 1 + row.extra;
      if (row.unresolvedExact) ++exactCount;
    }
    if (items.contains(old.toStdString())) tree->setCurrentItem(items.at(old.toStdString()));
    for (auto& [id, item] : items) if (selection.contains(text(id))) item->setSelected(true);
  }
  auto removed = [this](const auto& id) { return !rows.contains(id); };
  std::erase_if(answers.confirmed, removed);
  std::erase_if(answers.included, removed);
  std::erase_if(answers.duplicates, removed);
  std::erase_if(fresh, removed);
  readyCount = counts[Ready];
  askCount = counts[Ask];
  const QStringList captions{tr("All"), tr("To Import"), tr("Needs Decision"), tr("Skipped"), tr("Submitted")};
  for (int i = All; i <= Submitted; ++i) stats[i]->setText(captions[i] + " " + QString::number(counts[i]));
  stats[Submitted]->setVisible(counts[Submitted] != 0);
  total->setText(tr("Total size: %1").arg(sizeText(bytes)));
  stats[All]->setToolTip(total->text());
  undo->setEnabled(canUndo);
  reverse->setEnabled(canUndo);
  undo->setToolTip(canUndo ? tr("Undo %1").arg(undoLabel) : tr("No edit to undo."));
  reverse->setToolTip(undo->toolTip());
  skipExact->setVisible(exactCount > 0);
  skipExact->setToolTip(tr("Unresolved exact duplicates: %1").arg(exactCount));
  arrange();
  alerts = index.unreadable;
  const auto& scan = value.at("scan");
  if (scan.at("completeness") != "complete") alerts.prepend(tr("Incomplete scan."));
  if (!scan.at("limits_hit").empty()) alerts << tr("A scan or unpacking limit was reached.");
  if (outside) {
    alerts << tr("%1 files outside the plan.").arg(outside);
    for (const auto& d : inventory.boundaries)
      if (d.outside_files) alerts << QDir::toNativeSeparators(name(*index.nodes.at(d.node).source));
  }
  incomplete->setText(alerts.isEmpty() ? QString{} : alerts.first());
  incomplete->setVisible(!alerts.empty());
  more->setVisible(!alerts.empty());
  auto* report = findChild<QPlainTextEdit*>("scanReport");
  if (alerts.empty() || !reuse) report->hide();
  report->setPlainText(alerts.join("\n"));
  more->setText(report->isHidden() ? tr("Show Details…") : tr("Hide Details"));
  if (!reuse && order != SizeOrder::plan) sortSources();
  rebuilding = true;
  filterRows();
  rebuilding = false;
  tree->verticalScrollBar()->setValue(position);
  if (!reuse && tree->currentItem()) tree->scrollToItem(tree->currentItem());
  refreshJobs();
  dialog->showActivity();
}
void ImportReview::filterRows() {
  if (editing) return;
  QSignalBlocker block(tree);
  QTreeWidgetItem* first = nullptr;
  auto* pinned = rebuilding ? tree->currentItem() : nullptr;
  for (QTreeWidgetItemIterator it(tree); *it; ++it) {
    auto* item = static_cast<SourceItem*>(*it);
    const bool candidate = item->filter != All;
    const bool visible = filter == All || item->filter == filter || (item == pinned && candidate && item->isSelected());
    if (item->isHidden() == visible) item->setHidden(!visible);
    if (!visible && item->isSelected()) item->setSelected(false);
    if (!visible || !candidate) continue;
    if (!first) first = item;
    if (filter == All) continue;
    for (auto* p = item->parent(); p; p = p->parent()) {
      if (!p->isHidden() && p->isExpanded()) break;
      p->setHidden(false);
      p->setExpanded(true);
    }
  }
  if (!tree->currentItem() || tree->currentItem()->isHidden() || tree->selectedItems().isEmpty())
    tree->setCurrentItem(first ? first : filter == All ? tree->topLevelItem(0) : nullptr);
  details();
}

std::string ImportReview::current() const {
  auto* item = tree->currentItem();
  return item ? item->data(0, Qt::UserRole + 1).toString().toStdString() : std::string{};
}
std::vector<std::string> ImportReview::selected() const {
  std::vector<std::string> ids;
  for (auto* item : tree->selectedItems()) {
    const auto id = item->data(0, Qt::UserRole + 1).toString().toStdString();
    if (rows.contains(id) && !submitted.contains(id)) ids.push_back(id);
  }
  return ids;
}
int ImportReview::remaining() const {
  return readyCount + askCount;
}
bool ImportReview::eventFilter(QObject* watched, QEvent* event) {
  if (watched == overview && event->type() == QEvent::Resize) {
    overview->setText(rules::elideMiddle(overview->property("path").toString(), font(), overview->width()));
  }
  return QWidget::eventFilter(watched, event);
}
void ImportReview::resizeEvent(QResizeEvent* event) {
  QWidget::resizeEvent(event);
  arrange();
}
void ImportReview::arrange() {
  int needed = tools->sizeHint().width() + rules::gap;
  for (auto* b : stats) if (!b->isHidden()) needed += b->sizeHint().width();
  const bool wrap = needed > width();
  if (wrap != (bar->count() > 1)) {
    if (wrap) { summary->removeItem(tools); bar->addLayout(tools); }
    else { bar->removeItem(tools); summary->addLayout(tools); }
  }
  total->setVisible(width() > total->sizeHint().width() + fontMetrics().horizontalAdvance("New Scan…  Show Imported  10000 still need a decision  Import 10000 Assets  Close") + 140);
}
void ImportReview::grouping() {
  const auto items = tree->selectedItems();
  for (int i = 0; i < 3; ++i) {
    QString why;
    if (items.empty()) why = tr("Select a folder.");
    QSet<QTreeWidgetItem*> targets;
    for (auto* item : items) {
      const auto& node = *index.nodes.at(nodeId(item).toStdString()).source;
      auto* target = i == 2 ? item->parent() : item;
      if (node.at("kind") != "directory" || node.at("status") != "available") why = tr("Select an available folder.");
      else if (!target) why = tr("This is a source root.");
      else if (locked(target)) why = tr("The folder contains submitted assets.");
      else if (i == 1 && !item->childCount()) why = tr("No subfolders to split.");
      if (!why.isEmpty()) break;
      targets.insert(target);
    }
    for (auto* target : targets)
      for (auto* p = target->parent(); p; p = p->parent())
        if (targets.contains(p)) why = tr("Select folders that do not overlap.");
    groups[i]->setEnabled(why.isEmpty());
    groups[i]->setToolTip(why.isEmpty() ? groups[i]->text() : why);
  }
}
QString ImportReview::problem(const Json& p) const {
  const auto code = p.value("code", "");
  if (code == "volume_missing") return tr("A volume is missing. Supply all parts and scan again.");
  if (code.starts_with("encrypted")) return tr("Password required. Encrypted archives cannot be imported.");
  if (code == "limit_exceeded") return tr("Unpacking limit reached (%1).").arg(field(p, "limit"));
  if (code == "entry_corrupt" || code == "corrupt" || code == "archive_corrupt") return tr("Damaged archive.");
  const auto message = guiMessage(p.value("message_id", ""));
  return message.isEmpty() || message.startsWith("am.") ? tr("Cannot read this item. Check the file and its permissions.") : message;
}

void ImportReview::describe(const std::string& id, Row& row) {
  const auto& c = *row.candidate;
  row.low = draft->inventory().payload_dir.value_or(false) && c.at("confidence") == "low" && !answers.confirmed.contains(id);
  row.extra = 0;
  row.unresolvedExact = false;
  auto& q = row.prompt;
  q = {};
  QString action;
  if (row.filter == Submitted) {
    action = submitted.at(id).status;
    q.title = action;
  } else if (row.filter == Ready) {
    action = tr("Import");
    q.title = tr("Ready to Import");
    q.explanation = answers.confirmed.contains(id) ? tr("Boundary confirmed.") : row.reason;
  } else if (row.filter == Skip) {
    const auto why = answers.duplicates.contains(id) ? tr("exact duplicate") : tr("your choice");
    q.title = tr("Skipped: %1").arg(why);
    action = tr("Skip · %1").arg(why);
    if (row.blocked) q.explanation = tr("This asset cannot be imported.");
    else if (row.low) q.explanation = tr("Confirm the boundary to return this asset to the plan.");
    else if (!c.at("matches").empty()) {
      q.kind = Match;
      q.explanation = row.exact ? tr("Exact duplicate") : tr("Possible duplicate");
      if (std::all_of(c.at("matches").begin(), c.at("matches").end(), [&](const auto& m) {
            return imp::match_kind(c, m) == imp::MatchKind::name_size;
          })) q.explanation += " " + tr("Only names and sizes were compared.");
    }
  } else {
    auto ask = [&](Question kind, QString caption, QString why, std::string entry = {}, int parts = 0) {
      if (q.kind != None) ++row.extra;
      if (q.kind == None || kind < q.kind) q = {kind, caption, why, entry, parts};
    };
    const auto has = [&](const char* reason) {
      const auto& list = c.at("reasons");
      return std::find(list.begin(), list.end(), reason) != list.end();
    };
    const bool ready = c.at("kind") == "ready_asset";
    if (ready && !c.contains("asset_id")) {
      ask(Invalid, has("archive_limit_exceeded") ? tr("Scan limit reached") : tr("Invalid ready asset"),
          tr("The manifest could not be validated. Check the source and scan again."));
    } else if (ready && has("ready_asset_exclusion_conflict")) {
      ask(Invalid, tr("File rule conflicts with this asset"), tr("Files inside a ready asset cannot be changed."));
    } else if (row.blocked) {
      ask(Invalid, tr("Already in the library"), tr("This asset ID already exists. Compare revisions in Matches."));
    } else {
      std::map<std::string, const Json*> entries;
      for (const auto& e : c.at("entries")) entries.emplace(entryKey(e), &e);
      auto active = [&](std::string key) {
        while (entries.contains(key)) {
          const auto& e = *entries.at(key);
          if (e.contains("node")) return e.at("decision") == "include";
          if (e.at("decision") != "expand") return false;
          key = str(index.nodes.at(key).source->at("archive"));
        }
        for (const auto& set : c.at("volume_sets"))
          if (set.at("id") == key) return entries.at(str(set.at("members").front()))->at("decision") == "include";
        return false;
      };
      bool unavailable = false;
      for (const auto& e : c.at("entries")) {
        if (e.at("decision") == "exclude" || e.at("decision") == "skip") continue;
        const auto& key = entryKey(e);
        const auto& n = *index.nodes.at(key).source;
        if (e.contains("archive_entry") && !active(str(n.at("archive")))) continue;
        const auto file = name(n);
        const auto* a = archives.contains(key) && active(key) ? archives.at(key) : nullptr;
        const auto* problemInfo = n.contains("problem") ? &n.at("problem") :
            a && a->contains("problem") ? &a->at("problem") : nullptr;
        int parts = 0;
        bool unconfirmed = false;
        QString missing;
        for (const auto& set : c.at("volume_sets")) {
          if (set.at("members").front() != key) continue;
          parts = int(set.at("members").size());
          unconfirmed = set.at("confirmed") == false;
          QStringList lost;
          for (const auto& index : set.at("missing_indices")) lost << QString::number(index.get<quint64>());
          if (!lost.empty()) missing = lost.join(", ");
        }
        if (problemInfo || unconfirmed || (a && a->at("status") != "listed")) {
          const auto code = problemInfo ? problemInfo->value("code", "") : std::string{};
          QString caption = !missing.isEmpty() || code == "volume_missing" ? tr("Missing volume") :
            code.starts_with("encrypted") ? tr("Password required") :
            code == "limit_exceeded" ? tr("Unpacking limit reached") :
            (code.find("corrupt") != std::string::npos || code == "archive_invalid" || (a && a->at("status") == "corrupt")) ? tr("Damaged archive") :
            unconfirmed ? tr("Unconfirmed volumes") : tr("Cannot read file");
          QString why = problemInfo ? problem(*problemInfo) : tr("Check the source and scan again.");
          if (!missing.isEmpty()) why += tr(" Missing parts: %1").arg(missing);
          ask(Damage, caption, file + " · " + why, key, parts);
          unavailable |= n.at("status") == "unavailable";
          continue;
        }
        if (a && a->contains("name_encoding") && a->at("name_encoding").at("decision") == "ask")
          ask(Encoding, tr("Names look garbled"), tr("Choose the line that reads correctly for %1.").arg(file),
              a->contains("volume_set") ? str(a->at("volume_set")) : key);
        if (e.at("decision") == "ask") {
          const auto explanation = e.value("explanation_id", "");
          ask(File, tr("Choose what to do with %1").arg(file),
              explanation.starts_with("am.") ? guiMessage(explanation) : tr("Choose a file action in Contents."), key);
        }
      }
      if (row.low) ask(Boundary, tr("Is this one asset?"), row.reason);
      if (!answers.included.contains(id) || fresh.contains(id)) {
        if (!c.at("matches").empty()) {
          bool weak = true;
          for (const auto& m : c.at("matches")) weak &= imp::match_kind(c, m) == imp::MatchKind::name_size;
          auto reason = row.exact ? tr("The whole set or all inputs match a library asset.") :
              weak ? tr("Only names and sizes were compared.") : tr("The comparison found similarities. Check Matches before importing.");
          if (fresh.contains(id)) reason.prepend(tr("New library match. "));
          ask(Match, row.exact ? tr("Exact duplicate") : tr("Possible duplicate"), reason);
          row.unresolvedExact = row.exact;
        }
        if (!unavailable && has("has_unavailable"))
          ask(Unavailable, tr("Some sources could not be read"), tr("Only available files can be imported. See scan details."));
      }
    }
    if (q.kind == None) {
      qWarning() << "Import review:" << field(c, "action") << text(c.at("reasons").dump());
      ask(Review, tr("Review this asset"), tr("Check the files in Contents."));
    }
    action = q.kind == File ? tr("Choose file action") : q.title;
    if (row.extra) action += tr(" +%1").arg(row.extra);
  }
  static_cast<SourceItem*>(row.item)->filter = row.filter;
  row.item->setText(3, action);
  if (row.filter != Ready || row.item->toolTip(3) != q.explanation)
    row.item->setToolTip(3, row.filter == Ready ? q.explanation : (q.title + "\n" + q.explanation).toHtmlEscaped());
  if (row.filter == Ask) row.item->setIcon(3, icons::get(icons::Name::TriangleAlert));
  else if (!row.item->icon(3).isNull()) row.item->setIcon(3, {});
}

void ImportReview::compare(const Json& c) {
  std::vector<std::string> keys;
  const auto& row = rows.at(current());
  const auto& node = *index.nodes.at(row.node.toStdString()).source;
  auto source = node.at("kind") == "directory" ? tr("This folder") : field(node, "name");
  source += tr("\n%1 · %2").arg(row.files == 1 ? tr("1 file") : tr("%1 files").arg(row.files), sizeText(row.bytes));
  if (c.contains("revision")) source += tr(" · revision %1").arg(text(c.at("revision").dump()));
  for (const auto& m : c.at("matches")) {
    const auto& id = str(m.at("asset_id"));
    QString relation;
    switch (imp::match_kind(c, m)) {
      case imp::MatchKind::existing_asset: relation = tr("Already in the library"); break;
      case imp::MatchKind::duplicate: relation = tr("Exact duplicate"); break;
      case imp::MatchKind::possible: relation = tr("Possible duplicate"); break;
      case imp::MatchKind::name_size: relation = tr("Only names and sizes were compared."); break;
    }
    const auto right = index.library.contains(id) ? index.library.at(id) : tr("Unknown asset · %1").arg(text(id));
    auto* item = new QTreeWidgetItem(matches, {source + "\n" + relation, right});
    item->setToolTip(1, right.toHtmlEscaped() + "\n" + text(id));
    keys.push_back(id);
  }
  if (keys.empty() || !draft->matched_at()) return;
  lookupStop = {};
  dialog->worker.start([this, keys = std::move(keys), token = lookupStop.get_token(),
                        library = draft->matched_at()->library_id, path = dialog->window->libraryPath] {
    auto session = am::application::CatalogSession::open(path.toStdU16String(), {}, token);
    if (!session || session->library_id() != library) return;
    int i = 0;
    for (const auto& id : keys) {
      if (token.stop_requested()) return;
      const int pos = i++;
      auto detail = session->details(id, token);
      if (!detail || !detail->contains("files") || !detail->contains("asset")) continue;
      const auto& files = detail->at("files");
      quint64 sum = 0;
      for (const auto& file : files) sum += field(file, "size_bytes").toULongLong();
      auto extra = tr("\n%1 · %2").arg(files.size() == 1 ? tr("1 file") : tr("%1 files").arg(files.size()), sizeText(sum));
      const auto created = field(detail->at("asset"), "created_at");
      if (!created.isEmpty()) extra += tr("\nCreated %1").arg(localTime(created));
      QMetaObject::invokeMethod(this, [this, token, pos, extra] {
        if (token.stop_requested()) return;
        if (auto* item = matches->topLevelItem(pos)) item->setText(1, item->text(1) + extra);
      });
    }
  });
}
void ImportReview::tab(int i) {
  QSignalBlocker block(tabs);
  tabs->setCurrentIndex(i);
  files();
}
void ImportReview::details() {
  if (editing || !draft) return;
  lookupStop.request_stop();
  grouping();
  auto ids = selected();
  auto key = current();
  const auto items = tree->selectedItems();
  const int count = int(std::count_if(items.begin(), items.end(), [](auto* i) { return i->data(0, Qt::UserRole+1).isValid(); }));
  const bool multi = count > 1 || (count && !rows.contains(key));
  if (shown != key || multi) frame->setMinimumHeight(0);
  shown = key;
  for (auto* b : {confirm, merge, accept, skip, jump, omit, choose, job}) b->hide();
  scope->hide();
  warning->hide();
  encoding->clear();
  encoding->hide();
  matches->clear();
  contents->clear();
  title->setVisible(!multi && rows.contains(key));
  overview->setVisible(!multi && rows.contains(key));
  tabs->setVisible(!multi && rows.contains(key));
  frame->show();
  pending->clear();
  pending->show();
  if (multi) {
    heading->setText(tr("%1 assets selected").arg(count));
    int blocked = 0, low = 0, skipped = 0;
    for (const auto& id : ids) {
      const auto& r = rows.at(id);
      blocked += r.blocked;
      low += r.low && !r.blocked;
      skipped += r.filter == Skip;
    }
    QStringList notes;
    if (int(ids.size()) < count) notes << tr("%1 submitted and locked.").arg(count - ids.size());
    if (blocked) notes << tr("Import unavailable: %1 blocked.").arg(blocked);
    if (low) notes << tr("Confirm %1 boundaries first.").arg(low);
    if (skipped) notes << tr("%1 already skipped.").arg(skipped);
    if (low && low < int(ids.size())) notes << tr("%1 do not need confirmation.").arg(ids.size() - low);
    pending->setText(notes.join(" "));
    accept->setText(tr("Import"));
    accept->setEnabled(!blocked && !low);
    accept->setToolTip(notes.empty() ? tr("Include selected assets") : pending->text());
    accept->setVisible(!ids.empty());
    confirm->setVisible(low > 0);
    skip->setVisible(int(ids.size()) > skipped);
    job->setVisible(int(ids.size()) < count);
    return;
  }
  if (!rows.contains(key)) {
    auto* item = tree->currentItem();
    heading->setText(item ? item->text(0) : tr("Select a source or change the filter."));
    pending->setText(item ? item->toolTip(3) : QString{});
    return;
  }
  const auto& row = rows.at(key);
  const auto& c = *row.candidate;
  const auto& q = row.prompt;
  const bool sent = row.filter == Submitted;
  const bool skipped = row.filter == Skip;
  title->show();
  title->setReadOnly(sent || c.at("kind") == "ready_asset");
  title->setText(field(c, "title_hint"));
  title->setCursorPosition(0);
  const auto& source = *index.nodes.at(row.node.toStdString()).source;
  auto path = field(draft->inventory().value.at("roots").at(c.at("root").get<std::size_t>()), "path");
  if (!field(source, "path").isEmpty()) path += "/" + field(source, "path");
  path = QDir::toNativeSeparators(path);
  overview->setProperty("path", path);
  overview->setText(rules::elideMiddle(path, font(), overview->width()));
  overview->setToolTip(path.toHtmlEscaped());
  overview->show();
  heading->setText(sent ? submitted.at(key).status : q.title);
  pending->setText(q.explanation);
  pending->setVisible(!pending->text().isEmpty());
  job->setVisible(sent);
  skip->setVisible(!sent && !skipped);
  accept->setText(q.kind == Match || q.kind == Unavailable || (skipped && !c.at("matches").empty()) ?
                  tr("Import Anyway") : tr("Import"));
  accept->setAccessibleName(tr("Include selected assets"));
  accept->setToolTip(accept->accessibleName());
  accept->setEnabled(!row.blocked);
  accept->setVisible(!row.blocked && (q.kind == Match || q.kind == Unavailable || q.kind == Review || (skipped && !row.low)));
  confirm->setVisible(q.kind == Boundary || (skipped && row.low && !row.blocked));
  if (q.kind == Boundary) {
    auto* parent = row.item->parent();
    const bool enabled = parent && !locked(parent);
    merge->show();
    merge->setEnabled(enabled);
    merge->setToolTip(enabled ? tr("Group the entire parent folder.") : tr("No available parent folder."));
    if (enabled) {
      scope->setText(tr("Everything in “%1” becomes one asset.").arg(parent->text(0)));
      scope->show();
    }
  }
  if (q.kind == Damage) {
    omit->setText(q.volumes ? tr("Exclude All Volumes") : tr("Exclude This File"));
    omit->setToolTip(q.volumes ? tr("Parts to exclude: %1").arg(q.volumes) : pending->text());
    omit->setVisible(c.at("kind") != "ready_asset");
  }
  jump->setVisible(q.kind == File);
  if (q.kind == Encoding) {
    auto options = draft->encoding_options(q.entry);
    if (options) for (const auto& o : *options) {
      QStringList samples;
      for (const auto& s : o.at("sample")) samples << text(str(s));
      const auto code = field(o, "encoding");
      encoding->addItem(code + " · " + samples.join(", "), QStringList{text(q.entry), code});
    }
    encoding->show();
    choose->setVisible(encoding->count() > 0);
  }
  QStringList notes, hints;
  for (const auto& w : c.at("warnings")) notes << (w == "case_collision" ? tr("Some names differ only in letter case.") : guiMessage(str(w)));
  for (const auto& e : c.at("entries")) {
    const auto& id = entryKey(e);
    if (archives.contains(id) && archives.at(id)->contains("name_encoding")) {
      const auto& enc = archives.at(id)->at("name_encoding");
      if (enc.contains("chosen")) notes << tr("%1 · %2").arg(name(*index.nodes.at(id).source), field(enc, "chosen"));
    }
  }
  warning->setText(notes.join(" · "));
  warning->setVisible(!notes.empty());
  if (c.at("context").contains("sources"))
    for (const auto& v : c.at("context").at("sources")) hints << tr("Source: %1 · not confirmed").arg(field(v, "name"));
  for (auto k : {"suggested_links", "filtered_links"})
    for (const auto& link : c.at(k))
      hints << (link.at("ad") == true ? tr("Filtered link: %1 · not confirmed") : tr("Link: %1 · not confirmed")).arg(field(link, "url"));
  suggestions->setPlainText(hints.join("\n"));
  compare(c);
  tabs->show();
  {
    QSignalBlocker block(tabs);
    tabs->setTabText(0, tr("Contents %1").arg(c.at("entries").size()));
    tabs->setTabText(1, tr("Matches %1").arg(matches->topLevelItemCount()));
    tabs->setTabText(2, tr("Suggestions %1").arg(hints.size()));
    tabs->setTabVisible(1, matches->topLevelItemCount() > 0);
    tabs->setTabVisible(2, !hints.empty());
    tab(preferred >= 0 && tabs->isTabVisible(preferred) ? preferred :
        q.kind == Match || (row.blocked && matches->topLevelItemCount()) ? 1 : 0);
  }
  frame->layout()->activate();
  frame->setMinimumHeight(qMax(frame->minimumHeight(), frame->sizeHint().height()));
}
void ImportReview::files() {
  if (editing || tabs->currentIndex() != 0) return;
  const auto key = current();
  contents->clear();
  if (rows.contains(key)) {
    for (const auto& e : rows.at(key).candidate->at("entries")) {
      const auto& id = entryKey(e);
      const auto& node = *index.nodes.at(id).source;
      const auto action = field(e, "decision");
      auto* item = new QTreeWidgetItem(contents, {QDir::toNativeSeparators(name(node)), action == "include" ?
          (archives.contains(id) && e.contains("archive_entry") ? tr("Keep as a File") : tr("Import")) :
          action == "exclude" ? tr("Leave Out") : action == "expand" ? tr("Unpack") :
          action == "skip" ? tr("Unavailable") : tr("Needs Decision")});
      item->setData(1, Qt::UserRole, action);
      item->setToolTip(0, name(node).toHtmlEscaped());
      item->setData(0, Qt::UserRole, text(id));
    }
  }
  contents->setCurrentItem(contents->topLevelItem(0));
  updateEntry();
}
void ImportReview::updateEntry() {
  if (editing) return;
  const auto id = nodeId(contents->currentItem()).toStdString();
  const auto action = id.empty() ? QString{} : contents->currentItem()->data(1, Qt::UserRole).toString();
  const bool valid = !submitted.contains(current()) && !id.empty() && rows.contains(current()) &&
      rows.at(current()).candidate->at("kind") != "ready_asset" && action != "skip";
  const bool nested = valid && index.nodes.at(id).source->contains("archive") && archives.contains(id);
  include->setText(nested ? tr("Keep as a File") : tr("Import"));
  include->setAccessibleName(nested ? tr("Keep archive as a file") : tr("Include selected file"));
  include->setToolTip(include->accessibleName());
  include->setVisible(valid && action != "include" && index.nodes.at(id).source->at("status") == "available");
  exclude->setVisible(valid && action != "exclude");
  expand->setVisible(nested && action != "expand" && archives.at(id)->at("status") == "listed");
}
void ImportReview::contentMenu(QPoint point) {
  auto* menu = new QMenu(contents);
  menu->setAttribute(Qt::WA_DeleteOnClose);
  for (auto* b : {include, exclude, expand})
    if (b->isVisible()) menu->addAction(b->text(), b, &QPushButton::click);
  if (menu->actions().empty()) { menu->deleteLater(); return; }
  if (point.isNull()) point = contents->visualItemRect(contents->currentItem()).center();
  menu->popup(contents->viewport()->mapToGlobal(point));
}
void ImportReview::edit(std::function<am::Result<void>(Draft&)> operation, bool reversing, std::vector<std::string> resolved, std::function<void(Answers&)> remember) {
  if (editing) return;
  if (!reversing && sender() && qobject_cast<QPushButton*>(sender()))
    undoLabel = qobject_cast<QPushButton*>(sender())->text();
  editing = true;
  lookupStop.request_stop();  // The edit shares its worker with the match details.
  hold();
  dialog->report({});
  // Most edits finish at once. Showing the note for them would shift the page.
  QTimer::singleShot(400, this, [this, serial = ++editSerial] {
    if (editing && serial == editSerial) dialog->report(tr("Updating the plan…"));
  });
  dialog->worker.start([this, operation = std::move(operation), reversing, remember, resolved = std::move(resolved)] {
    auto done = operation(*draft);
    QMetaObject::invokeMethod(this, [this, done = std::move(done), reversing, remember, resolved] {
      editing = false;
      if (done) {
        canUndo = !reversing;
        if (reversing) { fresh = beforeEdit; answers = previousAnswers; }
        else {
          previousAnswers = answers;
          if (remember) remember(answers);
          beforeEdit = fresh;
          for (const auto& id : resolved) fresh.erase(id);
        }
      }
      setEnabled(true);
      dialog->report(done ? std::exchange(editNote, QString{}) : guiMessage(done.error()));
      rebuild();
      restoreFocus();
      emit idle();
    });
  });
}
void ImportReview::entry(imp::EntryEdit op) {
  edit([key = current(), id = nodeId(contents->currentItem()).toStdString(), op](auto& d) {
    return d.set_entry(key, id, op);
  });
}
void ImportReview::saveTitle() {
  if (editing || !draft || !rows.contains(current()) || title->isReadOnly() || !title->isModified() || !title->isEnabled()) return;
  title->setModified(false);
  // Leaving the field also commits it. Finish here, with the page enabled,
  // so that the click which took the focus still reaches its target.
  const auto done = draft->rename(current(), title->text().toStdString());
  if (done) {
    // The draft publishes a new candidate list. Only its addresses changed.
    for (const auto& c : draft->inventory().value.at("candidates")) rows.at(str(c.at("id"))).candidate = &c;
    indexArchives();
    beforeEdit = fresh;
    previousAnswers = answers;
    canUndo = true;
    undo->setEnabled(true);
    reverse->setEnabled(true);
    undoLabel = tr("Rename");
    undo->setToolTip(tr("Undo %1").arg(undoLabel));
    tree->currentItem()->setText(0, title->text());
  }
  dialog->report(done ? QString{} : guiMessage(done.error()));
  details();
}
void ImportReview::hold() {
  // A disabled page gives up the keyboard focus.
  auto* widget = QApplication::focusWidget();
  focused = widget && isAncestorOf(widget) ? widget : nullptr;
  setEnabled(false);
}
void ImportReview::restoreFocus() {
  auto* widget = std::exchange(focused, nullptr).data();
  if (!widget || (QApplication::focusWidget() && !dialog->isAncestorOf(QApplication::focusWidget()))) return;
  (widget->isEnabled() && widget->isVisible() ? widget : tree)->setFocus();
}
void ImportReview::decide(bool confirmOnly, imp::DraftAction action) {
  auto ids = selected();
  if (confirmOnly) std::erase_if(ids, [this](const auto& id) { return !rows.at(id).low || rows.at(id).blocked; });
  else if (action == imp::DraftAction::skip)
    std::erase_if(ids, [this](const auto& id) { return rows.at(id).filter == Skip; });
  // A skip overrides confirmation in the draft. For a skipped selection with
  // no match or unreadable source, publish both calls together. Undo of the
  // inclusion restores Skip, and previousAnswers restores the boundary prompt.
  const bool resume = confirmOnly && std::all_of(ids.begin(), ids.end(), [this](const auto& id) {
    const auto& row = rows.at(id);
    const auto& c = *row.candidate;
    const auto& reasons = c.at("reasons");
    return row.filter == Skip && c.at("matches").empty() &&
        std::find(reasons.begin(), reasons.end(), "has_unavailable") == reasons.end();
  });
  edit([ids, action, confirmOnly, resume](auto& d) {
    if (!confirmOnly) return d.set_action(ids, action);
    auto result = d.confirm_boundary(ids);
    if (!result || !resume) return result;
    auto included = d.set_action(ids, imp::DraftAction::import);
    if (!included) (void)d.undo();
    return included;
  }, false, confirmOnly ? std::vector<std::string>{} : ids, [=](Answers& a) {
    for (const auto& id : ids) {
      a.duplicates.erase(id);
      if (confirmOnly) a.confirmed.insert(id);
      else if (action == imp::DraftAction::import) a.included.insert(id);
      else a.included.erase(id);
    }
  });
}
void ImportReview::regroup(int action, bool parent) {
  std::vector<std::string> ids;
  for (auto* item : tree->selectedItems()) ids.push_back(nodeId(parent ? item->parent() : item).toStdString());
  const auto op = static_cast<imp::BoundaryEdit>(action);
  undoLabel = groups[parent ? 2 : action]->text();
  edit([this, ids, op](auto& d) -> am::Result<void> {
    auto change = d.change_boundaries(op, ids);
    if (!change) return change.error();
    const auto count = change->reset_entries.size() + change->reset_candidates.size();
    if (count) editNote = tr("%1 decisions reset by the boundary change.").arg(count);
    return {};
  });
}

void ImportReview::clearPlan() {
  readyCount = askCount = questionCount = 0;
  startingRun.clear();
  queueError.clear();
  QSignalBlocker block(tree);
  tree->clear();
  rows.clear();
  submitted.clear();
  fresh.clear();
  beforeEdit.clear();
  imported.clear();
  index = {};
  lookupStop.request_stop();
  draft.reset();
}

bool ImportReview::locked(QTreeWidgetItem* target) const {
  // A group edit must never absorb the input of a previously queued run.
  for (const auto& [key, run] : submitted) {
    auto* root = rows.at(key).item;
    for (auto* p = root; p; p = p->parent()) if (p == target) return true;
    for (auto* p = target; p; p = p->parent()) if (p == root) return true;
  }
  return false;
}
void ImportReview::updateRunButton() {
  const auto ready = readyCount;
  const auto* jobs = dialog->window->jobsWindow;
  launch->setEnabled(ready > 0 && jobs->writable());
  launch->setVisible(remaining() || submitted.empty());
  launch->setText(ready == 1 ? tr("Import 1 Asset") : tr("Import %1 Assets").arg(ready));
  launch->setToolTip(!jobs->writable() ? jobs->blocked : ready ? tr("Submit all ready assets to Job Center.") : tr("No assets are ready to import."));
  left->setText(jobs->writable() ? askCount == 1 ? tr("1 still needs a decision") :
                tr("%1 still need a decision").arg(askCount) : jobs->blocked);
  if (jobs->writable() && !askCount) left->clear();
  showImported->setVisible(!imported.empty());
  showImported->setDefault(!remaining() && !imported.empty());
  launch->setDefault(remaining() > 0 && launch->isEnabled());
  banner->setVisible(!submitted.empty());
}
void ImportReview::refreshJobs() {
  if (!draft || editing) return;
  if (submitted.empty()) return updateRunButton();
  const auto& entries = dialog->window->jobsWindow->rows.entries;
  if (starting() && entries.contains(startingRun)) {
    startingRun.clear();
    if (!queueError.isEmpty()) dialog->report({});
    queueError.clear();
    dialog->showActivity();
  }
  using State = am::contracts::JobState;
  std::map<std::string, const JobRow*> children;
  for (const auto& child : entries) {
    if (child.job.type != "import.asset" || !child.job.parent_id) continue;
    const auto id = child.params["candidate_id"].toString().toStdString();
    const auto run = submitted.find(id);
    if (run != submitted.end() && run->second.job == text(*child.job.parent_id)) children[id] = &child;
  }
  int success = 0, skipped = 0, cancelled = 0, failed = 0, unknown = 0;
  bool running = false, needs = false, paused = false;
  imported.clear();
  for (auto& [id, run] : submitted) {
    const bool child = children.contains(id);
    const auto parent = entries.constFind(run.job);
    const auto* record = child ? children.at(id) : parent == entries.cend() ? nullptr : &parent.value();
    auto state = record ? record->job.state : State::queued;
    auto result = record ? record->result : QJsonObject{};
    if (!child && record) {
      if (state == State::running) state = State::queued;
      for (const auto& value : record->result["candidates"].toArray())
        if (value.toObject()["candidate_id"].toString() == text(id)) { result = value.toObject(); break; }
    }
    auto reason = record ? record->warnings.value(0) : QString{};
    if (reason.isEmpty() && result.contains("message_id")) reason = guiMessage(result["message_id"].toString().toStdString());
    const auto outcome = result["status"].toString();
    run.asset.clear();
    switch (state) {
      case State::queued: run.status = tr("Waiting"); break;
      case State::running: running = true; run.status = tr("Importing"); break;
      case State::paused: paused = true; run.status = tr("Paused"); break;
      case State::waiting_resources: run.status = tr("Waiting"); break;
      case State::needs_decision: needs = true; run.status = tr("Needs an answer"); break;
      case State::cancelled: ++cancelled; run.status = tr("Cancelled"); break;
      case State::resource_error:
      case State::cannot_continue_safely:
      case State::failed: ++failed; run.status = tr("Failed"); break;
      case State::succeeded:
        if (outcome == "created" || outcome == "imported" || outcome == "already_imported") {
          ++success;
          run.status = outcome == "already_imported" ? tr("Already imported") : tr("Imported");
          run.asset = result["asset_id"].toString(record->params["asset_id"].toString());
          if (!run.asset.isEmpty()) imported.insert(run.asset);
        } else if (outcome == "skipped") { ++skipped; run.status = tr("Skipped"); }
        else if (outcome == "failed") { ++failed; run.status = tr("Failed"); }
        else if (outcome == "deferred") { needs = true; run.status = tr("Deferred"); }
        else { ++unknown; run.status = tr("Result unknown. Open Job Center."); }
        break;
    }
    if (!reason.isEmpty() && state != State::running && state != State::queued && run.asset.isEmpty())
      run.status += " · " + reason;
    auto* item = rows.at(id).item;
    if (item->text(3) != run.status) {
      item->setText(3, run.status);
      item->setToolTip(3, run.status.toHtmlEscaped());
      if (item == tree->currentItem() && tree->selectedItems().size() == 1) heading->setText(run.status);
    }
  }
  const int done = success + skipped + cancelled + failed;
  const int count = int(submitted.size());
  meter->setRange(0, count);
  meter->setValue(done);
  auto status = running ? tr("Importing %1 of %2").arg(done).arg(count) :
      done == count ? tr("Finished") : needs ? tr("Needs an answer") : paused ? tr("Paused") :
      unknown ? tr("Result unknown. Open Job Center.") : tr("Waiting");
  if (!running) status += tr(" · %1 of %2").arg(done).arg(count);
  if (done) status += tr(" · Imported %1 · Skipped %2 · Cancelled %3 · Failed %4").arg(success).arg(skipped).arg(cancelled).arg(failed);
  progress->setText(status);
  updateRunButton();
}

void ImportReview::queue() {
  auto* window = dialog->window;
  if (editing || window->finishing || !window->jobsWindow->writable()) return;
  std::set<std::string> selection, pendingIds;
  for (const auto& [key, row] : rows) {
    if (row.filter == Ready) selection.insert(key);
    if (row.filter == Ready || row.filter == Ask) pendingIds.insert(key);
  }
  if (selection.empty()) return;
  editing = true;
  lookupStop.request_stop();
  ++editSerial;
  hold();
  dialog->report(tr("Checking library matches…"));
  dialog->worker.start([this, owner = window->owner, path = window->libraryPath, selection, pendingIds,
                        token = dialog->stop.get_token()] {
    std::set<std::string> added;
    QString job;
    QMap<QString, QString> names;
    auto prepare = [&]() -> am::Result<void> {
      auto currentStamp = draft->matches_current();
      if (!currentStamp) return currentStamp.error();
      if (!*currentStamp) {
        auto changes = draft->rematch(token);
        if (!changes) return changes.error();
        index.lookup(*draft, path.toStdU16String(), token);
        for (const auto& id : changes->new_matches) if (pendingIds.contains(id)) added.insert(id);
        for (const auto& id : changes->exact_after_decision) if (pendingIds.contains(id)) added.insert(id);
        if (!added.empty()) return {};
      }
      auto plan = draft->plan();
      if (!plan) return plan.error();
      auto labels = imp::job_source_names(*plan);
      if (labels) for (const auto& id : selection)
        if (auto it = labels->find(id); it != labels->end()) names.insert(text(id), text(it->second));
      return owner->write([&](auto& catalog) -> am::Result<void> {
        if (catalog.library().config().library_id != owner->library_id()) return am::Error::make(
            am::Errc::conflict, "Library changed").id("am.library.config_invalid");
        auto run = am::application::queue_import(catalog, std::move(*plan), selection);
        if (!run) return run.error();
        job = text(run->job_id);
        return {};
      });
    };
    auto done = prepare();
    QMetaObject::invokeMethod(this, [this, job, done = std::move(done), selection, added, names = std::move(names)] {
      editing = false;
      setEnabled(true);
      if (!done) dialog->report(guiMessage(done.error()));
      else if (!added.empty()) {
        fresh.insert(added.begin(), added.end());
        beforeEdit.insert(added.begin(), added.end());
        dialog->report(tr("Review new library matches before importing. Affected assets: %1").arg(added.size()));
        filter = Ask;
        stats[Ask]->setChecked(true);
      } else {
        for (const auto& id : selection) submitted.emplace(id, Run{job, tr("Waiting"), {}});
        canUndo = false;  // Never undo across the admission boundary.
        auto* window = dialog->window;
        startingRun = job;
        queueError.clear();
        window->jobsWindow->submittedNames.insert(job, names);
        window->jobsWindow->startQueue(true);
        window->readLibrary(true);
        dialog->report({});
        filter = All;
        stats[All]->setChecked(true);
      }
      rebuild();
      if (!added.empty()) {
        for (QTreeWidgetItemIterator it(tree); *it; ++it) {
          const auto key = (*it)->data(0, Qt::UserRole + 1).toString().toStdString();
          if (!added.contains(key)) continue;
          tree->setCurrentItem(*it, 0, QItemSelectionModel::ClearAndSelect);
          tree->scrollToItem(*it);
          if (rows.at(key).prompt.kind == Match) tab(1);
          break;
        }
      }
      restoreFocus();
      emit idle();
    });
  });
}
