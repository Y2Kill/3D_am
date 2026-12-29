#include "import_review.hpp"
#include "asset_model.hpp"
#include "import_dialog.hpp"
#include "window.hpp"
#include "catalog.hpp"
#include "job_center.hpp"
#include "am/application/import_service.hpp"
#include "am/application/window_owner.hpp"
#include "translations.hpp"
#include "am/application/catalog_session.hpp"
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
                     ImportReview::tr(" · revision %1").arg(row.at("revision").get<qint64>());
    }
  }
}

ImportReview::ImportReview(ImportDialog* parent) : QWidget(parent), dialog(parent) {
  auto* main = new QVBoxLayout(this);
  main->setContentsMargins(0, 0, 0, 0);
  auto* summary = new QHBoxLayout;
  main->addLayout(summary);
  auto* choices = new QButtonGroup(this);
  for (int i = All; i <= Skip; ++i) {
    stats[i] = button(summary, {}, "summary");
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
  summary->addWidget(total);
  incomplete = label(this);
  incomplete->setObjectName("incompleteScan");
  main->addWidget(incomplete);
  auto* tools = new QHBoxLayout;
  main->addLayout(tools);
  boundary = new QComboBox(this);
  boundary->setObjectName("boundaryAction");
  boundary->setAccessibleName(tr("Boundary action"));
  boundary->addItems({tr("Make This One Asset"), tr("Split into Subfolders"), tr("Merge into Parent")});
  apply = button(tools, tr("Apply"), "applyBoundary");
  tools->insertWidget(0, boundary);
  undo = button(tools, tr("Undo"), "undoImport");
  tools->addStretch();
  skipExact = button(tools, tr("Skip all exact duplicates"), "skipExact");
  auto* split = new QSplitter(this);
  split->setChildrenCollapsible(false);
  main->addWidget(split, 1);
  tree = table(split, "sourceTree", tr("Source tree"), {tr("Source"), tr("Files"), tr("Size"), tr("Confidence"), tr("Action")});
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
    menu->addAction(order == SizeOrder::plan ? tr("Largest first") :
                    order == SizeOrder::descending ? tr("Smallest first") : tr("Plan order"), this, cycle);
    menu->popup(tree->viewport()->mapToGlobal(point));
  });
  tree->setIndentation(15);
  tree->setSelectionMode(QAbstractItemView::ExtendedSelection);
  tree->setColumnWidth(1, 48);
  tree->setColumnWidth(2, 75);
  tree->setColumnWidth(3, 88);
  tree->setColumnWidth(4, 106);
  tabs = new QTabWidget(split);
  tabs->setAccessibleName(tr("Selected asset"));
  tabs->setObjectName("importTabs");
  auto* summaryPage = new QWidget;
  auto* form = new QVBoxLayout(summaryPage);
  auto* caption = new QLabel(tr("&Title"), summaryPage);
  title = new QLineEdit(summaryPage);
  title->setObjectName("importTitle");
  caption->setBuddy(title);
  form->addWidget(caption);
  form->addWidget(title);
  overview = label(summaryPage);
  form->addWidget(overview);
  form->addStretch();
  auto* scroll = new QScrollArea;
  scroll->setAccessibleName(tr("Overview"));
  scroll->setWidgetResizable(true);
  scroll->setWidget(summaryPage);
  tabs->addTab(scroll, tr("Overview"));
  auto* contentPage = new QWidget;
  auto* content = new QVBoxLayout(contentPage);
  contents = table(contentPage, "importContents", tr("Source files"), {tr("File or archive entry"), tr("Action")});
  content->addWidget(contents, 1);
  auto* fileButtons = new QHBoxLayout;
  content->addLayout(fileButtons);
  include = button(fileButtons, tr("Include"), "includeFile");
  include->setAccessibleName(tr("Include selected file"));
  include->setToolTip(include->accessibleName());
  expand = button(fileButtons, tr("Unpack"), "unpackFile");
  exclude = button(fileButtons, tr("Exclude"), "excludeFile");
  tabs->addTab(contentPage, tr("Contents"));
  suggestions = new QPlainTextEdit;
  suggestions->setReadOnly(true);
  suggestions->setAccessibleName(tr("Suggested sources and links"));
  tabs->addTab(suggestions, tr("Suggestions"));
  matches = table(this, "importMatches", tr("Library matches"), {tr("Source"), tr("Library asset")});
  matches->header()->setSectionResizeMode(1, QHeaderView::Stretch);
  matches->setUniformRowHeights(false);
  matches->setWordWrap(true);
  matches->setTextElideMode(Qt::ElideNone);
  tabs->addTab(matches, tr("Matches"));
  auto* issuePage = new QWidget;
  auto* problems = new QVBoxLayout(issuePage);
  issues = new QPlainTextEdit;
  issues->setObjectName("importIssues");
  issues->setReadOnly(true);
  issues->setAccessibleName(tr("Issues"));
  problems->addWidget(issues, 1);
  encoding = new QComboBox;
  encoding->setAccessibleName(tr("Archive name encoding and examples"));
  encoding->setObjectName("archiveEncoding");
  encoding->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
  problems->addWidget(encoding);
  choose = button(problems, tr("Use encoding"), "chooseEncoding");
  tabs->addTab(issuePage, tr("Issues"));
  split->setSizes({540, 420});
  auto* decisions = new QHBoxLayout;
  main->addLayout(decisions);
  pending = label(this);
  decisions->addWidget(pending, 1);
  confirm = button(decisions, tr("Confirm"), "confirmBoundary");
  accept = button(decisions, tr("Include"), "acceptImport");
  skip = button(decisions, tr("Skip"), "skipImport");
  auto* footer = new QHBoxLayout;
  main->addLayout(footer);
  auto* rescan = button(footer, tr("New scan…"), "newScan");
  showJobs = button(footer, tr("Job Center"), "importJobs");
  showImported = button(footer, tr("Show imported"), "showImported");
  left = label(this);
  left->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
  footer->addWidget(left, 1);
  auto* close = button(footer, tr("Close"), "hideImport");
  launch = button(footer, {}, "runImport");
  auto font = launch->font();
  font.setBold(true);
  launch->setFont(font);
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
  connect(close, &QPushButton::clicked, dialog, &QWidget::hide);
  connect(rescan, &QPushButton::clicked, dialog, &ImportDialog::newScan);
  connect(tree, &QTreeWidget::itemSelectionChanged, this, &ImportReview::details);
  connect(tree, &QTreeWidget::currentItemChanged, this, &ImportReview::details);
  connect(tabs, &QTabWidget::currentChanged, this, &ImportReview::files);
  connect(contents, &QTreeWidget::currentItemChanged, this, &ImportReview::updateEntry);
  connect(title, &QLineEdit::editingFinished, this, &ImportReview::saveTitle);
  connect(boundary, &QComboBox::currentIndexChanged, this, &ImportReview::details);
  connect(apply, &QPushButton::clicked, this, &ImportReview::regroup);
  connect(undo, &QPushButton::clicked, this, [this] { edit([](auto& d) { return d.undo(); }, true); });
  connect(confirm, &QPushButton::clicked, this, [this] { decide(true, imp::DraftAction::import); });
  connect(accept, &QPushButton::clicked, this, [this] { decide(false, imp::DraftAction::import); });
  connect(skip, &QPushButton::clicked, this, [this] { decide(false, imp::DraftAction::skip); });
  connect(skipExact, &QPushButton::clicked, this, [this] {
    std::vector<std::string> ids;
    for (const auto& [key, row] : rows) if (row.exact && row.filter != Submitted) ids.push_back(key);
    edit([ids](auto& d) { return d.set_action(ids, imp::DraftAction::skip); }, false, ids);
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
  tabs->setCurrentIndex(0);
  rebuild();
}
namespace {
class SourceItem final : public QTreeWidgetItem {
 public:
  using QTreeWidgetItem::QTreeWidgetItem;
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
  QSet<QString> selection;
  for (auto* item : tree->selectedItems()) selection.insert(nodeId(item));
  // An edit replaces every row. Keep the place the user was working in.
  QSet<QString> collapsed;
  for (QTreeWidgetItemIterator it(tree, QTreeWidgetItemIterator::HasChildren); *it; ++it)
    if (!(*it)->isExpanded()) collapsed.insert(nodeId(*it));
  const int position = tree->verticalScrollBar()->value();
  rows.clear();
  indexArchives();
  std::map<std::string, QString> reasons;
  std::map<std::string, std::string> base;
  std::size_t outside = 0;
  for (const auto& d : inventory.boundaries) {
    reasons[d.node] = reason(d);
    outside += d.outside_files;
    if (!d.candidate.empty()) base[d.candidate] = d.node;
  }
  std::map<std::string, QTreeWidgetItem*> items;
  int counts[5]{};
  quint64 bytes = 0;
  bool hasExact = false;
  {
    QSignalBlocker block(tree);
    tree->clear();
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
    for (const auto& id : index.folders) addNode(id);
    for (const auto& c : value.at("candidates")) {
      const auto& id = str(c.at("id"));
      auto& row = rows[id];
      row.candidate = &c;
      const auto& dirs = c.at("directories");
      const auto& node = base.contains(id) ? base.at(id) :
          !dirs.empty() ? str(dirs.front()) : entryKey(c.at("entries").front());
      row.node = text(node);
      auto* item = row.item = addNode(node);
      for (const auto& e : c.at("entries")) {
        if (!e.contains("node")) continue;
        const auto& n = index.nodes.at(entryKey(e));
        row.files += n.files;
        row.bytes += n.bytes;
      }
      bytes += row.bytes;
      for (const auto& m : c.at("matches")) {
        const auto kind = imp::match_kind(c, m);
        row.exact |= kind == imp::MatchKind::duplicate;
        row.blocked |= kind == imp::MatchKind::existing_asset;
      }
      row.blocked |= c.at("kind") == "ready_asset" && !c.contains("asset_id");
      row.filter = c.at("action") == "skip" ? Skip : c.at("action") == "ask" || row.blocked ? Ask : Ready;
      if (fresh.contains(id)) row.filter = Ask;
      if (submitted.contains(id)) row.filter = Submitted;
      hasExact |= row.exact && row.filter != Submitted && row.filter != Skip;
      ++counts[All];
      ++counts[row.filter];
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
      item->setText(3, c.at("confidence") == "low" ? tr("Low") : c.at("confidence") == "medium" ? tr("Medium") : tr("High"));
      item->setToolTip(3, row.reason);
      item->setText(4, row.filter == Submitted ? submitted.at(id).status : row.filter == Ask ? tr("Needs decision") : row.filter == Skip ? tr("Skip") : tr("Import"));
    }
    if (items.contains(old.toStdString())) tree->setCurrentItem(items.at(old.toStdString()));
    for (auto& [id, item] : items) if (selection.contains(text(id))) item->setSelected(true);
  }
  const QStringList captions{tr("Assets found"), tr("To import"), tr("Needs decision"), tr("Skipped")};
  for (int i = All; i <= Skip; ++i) stats[i]->setText(captions[i] + "\n" + QString::number(counts[i]));
  total->setText(tr("Total size\n%1").arg(sizeText(bytes)));
  undo->setEnabled(canUndo);
  skipExact->setEnabled(hasExact);
  QStringList alerts;
  if (value.at("scan").at("completeness") != "complete") {
    alerts << tr("Incomplete scan. See Issues.");
    if (!index.unreadable.empty()) alerts << index.unreadable.first();
    else if (!value.at("scan").at("limits_hit").empty()) alerts << tr("A scan or unpacking limit was reached.");
  }
  if (outside) alerts << tr("%1 files outside the plan.").arg(outside);
  incomplete->setText(alerts.join("  "));
  incomplete->setVisible(!alerts.empty());
  sortSources();
  filterRows();
  tree->doItemsLayout();
  tree->verticalScrollBar()->setValue(position);
  if (auto* item = tree->currentItem()) tree->scrollToItem(item);
  refreshJobs();
}
void ImportReview::filterRows() {
  if (editing) return;
  QSignalBlocker block(tree);
  QTreeWidgetItem* first = nullptr;
  for (QTreeWidgetItemIterator it(tree); *it; ++it) {
    const auto key = (*it)->data(0, Qt::UserRole + 1).toString().toStdString();
    const bool visible = rows.contains(key) && (filter == All || rows.at(key).filter == filter);
    (*it)->setHidden(!visible && filter != All);
    if (!visible && filter != All) (*it)->setSelected(false);
    if (!visible) continue;
    if (!first) first = *it;
    if (filter == All) continue;  // Folders the user collapsed stay closed.
    for (auto* p = (*it)->parent(); p; p = p->parent()) { p->setHidden(false); p->setExpanded(true); }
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
  return static_cast<int>(std::count_if(rows.begin(), rows.end(), [](const auto& r) {
    return r.second.filter == Ready || r.second.filter == Ask;
  }));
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

void ImportReview::details() {
  if (editing || !draft) return;
  auto ids = selected();
  bool blocked = false, exact = false, low = false;
  for (const auto& key : ids) {
    const auto& row = rows.at(key);
    blocked |= row.blocked;
    exact |= row.exact;
    low |= row.candidate->at("confidence") == "low";
  }
  const auto items = tree->selectedItems();
  apply->setEnabled(!items.empty() && std::all_of(items.begin(), items.end(), [&](auto* item) {
    auto* target = boundary->currentIndex() == 2 ? item->parent() : item;
    return target && !locked(target) && index.nodes.at(nodeId(item).toStdString()).source->at("kind") == "directory";
  }));
  pending->setText(tr("%1 selected · %2 remaining").arg(items.size()).arg(remaining()));
  accept->setText(exact ? tr("Include anyway") : tr("Include"));
  accept->setAccessibleName(exact ? tr("Include duplicate assets anyway") : tr("Include selected assets"));
  accept->setToolTip(accept->accessibleName());
  accept->setEnabled(!blocked && !ids.empty());
  skip->setEnabled(!ids.empty());
  confirm->setEnabled(low && !blocked);
  title->setEnabled(false);
  title->clear();
  matches->clear();
  suggestions->clear();
  contents->clear();
  encoding->clear();
  encoding->hide();
  choose->hide();
  const auto key = current();
  QStringList notes;
  if (!index.unreadable.empty()) notes << tr("Unreadable sources") << index.unreadable;
  if (!rows.contains(key)) {
    auto* item = tree->currentItem();
    overview->setText(item ? item->text(0) + "\n\n" + item->toolTip(3) : tr("Select a source or change the filter."));
    issues->setPlainText(notes.join("\n"));
    files();
    return;
  }
  const auto& row = rows.at(key);
  const auto& c = *row.candidate;
  title->setEnabled(row.filter != Submitted && c.at("kind") != "ready_asset");
  title->setText(field(c, "title_hint"));
  title->setCursorPosition(0);
  const auto& source = *index.nodes.at(row.node.toStdString()).source;
  auto path = field(draft->inventory().value.at("roots").at(c.at("root").get<std::size_t>()), "path");
  if (!field(source, "path").isEmpty()) path += "/" + field(source, "path");
  path = QDir::toNativeSeparators(path);
  QStringList info{path, row.files == 1 ? tr("1 file · %1").arg(sizeText(row.bytes))
                                      : tr("%1 files · %2").arg(row.files).arg(sizeText(row.bytes)),
                   row.item->text(3) + " — " + row.reason, row.item->text(4)};
  QStringList hints;
  if (c.at("context").contains("sources"))
    for (const auto& s : c.at("context").at("sources")) hints << tr("Folder context · unconfirmed\n%1").arg(field(s, "name"));
  for (auto k : {"suggested_links", "filtered_links"})
    for (const auto& link : c.at(k))
      hints << (link.at("ad") == true ? tr("Filtered link\n%1") : tr("Suggested link\n%1")).arg(field(link, "url"));
  suggestions->setPlainText(hints.empty() ? tr("No suggestions for this asset.") : hints.join("\n\n"));
  if (c.at("confidence") == "low" && row.filter == Ask) notes << row.reason;
  if (c.at("kind") == "ready_asset" && !c.contains("asset_id")) notes << tr("Invalid ready asset. Skip it and check the manifest.");
  for (const auto& m : c.at("matches")) {
    const auto& id = str(m.at("asset_id"));
    QString relation;
    switch (imp::match_kind(c, m)) {
      case imp::MatchKind::existing_asset: relation = tr("Already in the library. Only Skip is available."); break;
      case imp::MatchKind::duplicate: relation = tr("Exact duplicate"); break;
      case imp::MatchKind::possible: relation = tr("Possible duplicate"); break;
      case imp::MatchKind::name_size: relation = tr("Name and size only. Contents unverified."); break;
    }
    auto sourceLabel = title->text();
    if (c.contains("revision")) sourceLabel += tr(" · revision %1").arg(text(c.at("revision").dump()));
    const auto right = index.library.contains(id) ? index.library.at(id) : tr("Unknown asset · %1").arg(text(id));
    auto comparison = relation;
    comparison.replace(". ", ".\n");
    auto* item = new QTreeWidgetItem(matches, {sourceLabel + "\n" + comparison, right});
    item->setToolTip(0, path.toHtmlEscaped());
    item->setToolTip(1, right.toHtmlEscaped() + "\n" + text(id));
    item->setData(1, Qt::AccessibleTextRole, right + " " + text(id));
    notes << relation + "\n" + sourceLabel + " ↔ " + right;
    if (info.size() == 4) info << relation;
  }
  if (c.at("matches").empty()) new QTreeWidgetItem(matches, {tr("No matches")});
  for (const auto& e : c.at("entries")) {
    const auto& id = entryKey(e);
    const auto& n = *index.nodes.at(id).source;
    if (e.at("decision") == "exclude") continue;
    if (n.contains("problem")) notes << name(n) + " — " + problem(n.at("problem"));
    if (e.at("decision") == "ask") {
      const auto explanation = e.value("explanation_id", "");
      notes << name(n) + " — " + (explanation.starts_with("am.") ? guiMessage(explanation)
                                  : tr("Choose a file action in Contents, or skip the asset."));
    }
    if (!archives.contains(id)) continue;
    const auto& a = *archives.at(id);
    if (a.contains("problem")) notes << name(n) + " — " + problem(a.at("problem"));
    if (!a.contains("name_encoding")) continue;
    const auto& enc = a.at("name_encoding");
    if (enc.at("decision") != "ask") {
      if (enc.contains("chosen")) info << name(n) + " · " + field(enc, "chosen");
      continue;
    }
    notes << tr("Choose how to read names in %1.").arg(name(n));
    const auto owner = a.contains("volume_set") ? str(a.at("volume_set")) : id;
    auto options = draft->encoding_options(owner);
    if (options) for (const auto& o : *options) {
      QStringList samples;
      for (const auto& s : o.at("sample")) samples << text(str(s));
      const auto code = field(o, "encoding");
      encoding->addItem(code + " · " + samples.join(", ") + " — " + name(n), QStringList{text(owner), code});
    }
  }
  encoding->setVisible(encoding->count() > 0);
  choose->setVisible(encoding->count() > 0 && row.filter != Submitted);
  for (const auto& v : c.at("volume_sets"))
    if (!v.at("missing_indices").empty()) notes << tr("Missing volume numbers %1").arg(text(v.at("missing_indices").dump()));
  if (row.filter == Ask && notes.empty()) notes << tr("Review the files and choose an action.");
  for (const auto& warning : c.at("warnings"))
    notes << (warning == "case_collision" ? tr("Some names differ only in letter case.") : guiMessage(str(warning)));
  notes.removeDuplicates();
  issues->setPlainText(notes.empty() ? tr("No issues.") : notes.join("\n\n"));
  if (row.filter == Ask && !notes.empty()) info << tr("See Issues for decisions.");
  overview->setText(info.join("\n\n"));
  files();
}
void ImportReview::files() {
  if (editing || tabs->currentIndex() != 1) return;
  const auto key = current();
  contents->clear();
  if (rows.contains(key)) {
    const auto& c = *rows.at(key).candidate;
    for (const auto& e : c.at("entries")) {
      const auto& id = entryKey(e);
      const auto& node = *index.nodes.at(id).source;
      const auto action = field(e, "decision");
      auto* item = new QTreeWidgetItem(contents, {name(node), action == "include" ? tr("Include") :
          action == "exclude" ? tr("Exclude") : action == "expand" ? tr("Unpack") :
          action == "skip" ? tr("Unavailable") : tr("Needs decision")});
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
  const bool valid = !submitted.contains(current()) && !id.empty() && rows.contains(current()) && rows.at(current()).candidate->at("kind") != "ready_asset" &&
                     contents->currentItem()->data(1, Qt::UserRole).toString() != "skip";
  const bool nested = valid && index.nodes.at(id).source->contains("archive");
  include->setText(nested ? tr("Keep as file") : tr("Include"));
  include->setAccessibleName(nested ? tr("Keep archive as a file") : tr("Include selected file"));
  include->setToolTip(include->accessibleName());
  include->setEnabled(valid && index.nodes.at(id).source->at("status") == "available");
  exclude->setEnabled(valid);
  expand->setEnabled(nested && archives.contains(id) && archives.at(id)->at("status") == "listed");
}
void ImportReview::edit(std::function<am::Result<void>(Draft&)> operation, bool reversing, std::vector<std::string> resolved) {
  if (editing) return;
  editing = true;
  hold();
  dialog->report({});
  // Most edits finish at once. Showing the note for them would shift the page.
  QTimer::singleShot(400, this, [this, serial = ++editSerial] {
    if (editing && serial == editSerial) dialog->report(tr("Updating the plan…"));
  });
  dialog->worker.start([this, operation = std::move(operation), reversing, resolved = std::move(resolved)] {
    auto done = operation(*draft);
    QMetaObject::invokeMethod(this, [this, done = std::move(done), reversing, resolved] {
      editing = false;
      if (done) {
        canUndo = !reversing;
        if (reversing) fresh = beforeEdit;
        else {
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
  if (editing || !draft || !title->isModified() || !title->isEnabled()) return;
  title->setModified(false);
  // Leaving the field also commits it. Finish here, with the page enabled,
  // so that the click which took the focus still reaches its target.
  const auto done = draft->rename(current(), title->text().toStdString());
  if (done) {
    // The draft publishes a new candidate list. Only its addresses changed.
    for (const auto& c : draft->inventory().value.at("candidates")) rows.at(str(c.at("id"))).candidate = &c;
    indexArchives();
    beforeEdit = fresh;
    canUndo = true;
    undo->setEnabled(true);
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
  edit([ids, action, confirmOnly](auto& d) {
    return confirmOnly ? d.confirm_boundary(ids) : d.set_action(ids, action);
  }, false, confirmOnly ? std::vector<std::string>{} : ids);
}
void ImportReview::regroup() {
  std::vector<std::string> ids;
  for (auto* item : tree->selectedItems()) ids.push_back(nodeId(item).toStdString());
  const auto op = static_cast<imp::BoundaryEdit>(boundary->currentIndex());
  edit([this, ids, op](auto& d) -> am::Result<void> {
    auto change = d.change_boundaries(op, ids);
    if (!change) return change.error();
    const auto count = change->reset_entries.size() + change->reset_candidates.size();
    if (count) editNote = tr("%1 decisions reset by the boundary change.").arg(count);
    return {};
  });
}

void ImportReview::clearPlan() {
  QSignalBlocker block(tree);
  tree->clear();
  rows.clear();
  submitted.clear();
  fresh.clear();
  beforeEdit.clear();
  imported.clear();
  index = {};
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
  const auto ready = std::count_if(rows.begin(), rows.end(), [](const auto& pair) { return pair.second.filter == Ready; });
  const auto* jobs = dialog->window->jobsWindow;
  launch->setEnabled(ready > 0 && jobs->writable());
  launch->setText(ready == 1 ? tr("Import 1 Asset") : tr("Import %1 Assets").arg(ready));
  left->setText(jobs->writable() ? tr("%1 will remain").arg(remaining() - ready) : jobs->blocked);
  showImported->setVisible(!imported.empty());
  showJobs->setVisible(!submitted.empty());
}
void ImportReview::refreshJobs() {
  if (!draft || editing) return;
  auto* jobs = dialog->window->jobsWindow;
  using State = am::contracts::JobState;
  bool updateDetails = false;
  std::set<std::string> seen;
  for (const auto& child : std::as_const(jobs->rows.entries)) {
    if (child.job.type != "import.asset" || !child.job.parent_id) continue;
    const auto id = child.params["candidate_id"].toString().toStdString();
    if (!submitted.contains(id)) continue;
    auto& run = submitted.at(id);
    if (run.job != text(*child.job.parent_id)) continue;
    seen.insert(id);
    const auto state = child.job.state;
    const auto result = child.result["status"].toString();
    if (state == State::succeeded && (result == "created" || result == "imported" || result == "already_imported")) {
      run.status = tr("Imported");
      run.asset = child.result["asset_id"].toString(child.params["asset_id"].toString());
      if (!run.asset.isEmpty()) imported.insert(run.asset);
    } else if (state == State::failed || state == State::cannot_continue_safely || state == State::resource_error)
      run.status = tr("Failed");
    else if (state == State::cancelled) run.status = tr("Cancelled");
    else if (state == State::succeeded) run.status = tr("Skipped");
    else if (state == State::needs_decision || state == State::waiting_resources) run.status = tr("See Jobs");
    else run.status = tr("Queued");
    auto* item = rows.at(id).item;
    if (tree->currentItem() == item && item->text(4) != run.status) updateDetails = true;
    item->setText(4, run.status);
  }
  // A missing plan or unavailable archive host can finish a parent
  // before an import.asset record exists for every candidate.
  for (auto& [id, run] : submitted) {
    if (seen.contains(id)) continue;
    const auto parent = jobs->rows.entries.constFind(run.job);
    if (parent == jobs->rows.entries.cend()) continue;
    const auto state = parent->job.state;
    if (state == State::cancelled) run.status = tr("Cancelled");
    else if (state == State::failed || state == State::resource_error || state == State::cannot_continue_safely ||
             state == State::succeeded) run.status = tr("Failed");
    else if (state == State::needs_decision || state == State::waiting_resources) run.status = tr("See Jobs");
    else run.status = tr("Queued");
    auto* item = rows.at(id).item;
    if (tree->currentItem() == item && item->text(4) != run.status) updateDetails = true;
    item->setText(4, run.status);
  }
  if (updateDetails) details();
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
  ++editSerial;
  hold();
  dialog->report(tr("Checking library matches…"));
  dialog->worker.start([this, owner = window->owner, path = window->libraryPath, selection, pendingIds,
                        token = dialog->stop.get_token()] {
    std::set<std::string> added;
    QString job;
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
    QMetaObject::invokeMethod(this, [this, job, done = std::move(done), selection, added] {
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
        for (const auto& id : selection) submitted.emplace(id, Run{job, tr("Queued"), {}});
        canUndo = false;  // Never undo across the admission boundary.
        auto* window = dialog->window;
        window->jobsWindow->startQueue(true);
        window->readLibrary(true);
        dialog->report(tr("Follow import progress in Job Center."));
        filter = All;
        stats[All]->setChecked(true);
      }
      rebuild();
      if (!added.empty()) {
        tree->setCurrentItem(rows.at(*added.begin()).item);
        tabs->setCurrentIndex(3);
      }
      restoreFocus();
      emit idle();
    });
  });
}
