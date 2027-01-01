#include "window_rules.hpp"
#include "applications.hpp"
#include "working_copies.hpp"
#include "window.hpp"
#include "asset_model.hpp"
#include "am/application/open_copy.hpp"
#include "am/domain/file_types.hpp"
#include "am/foundation/uuid.hpp"
#include <QApplication>
#include <QCheckBox>
#include <QKeyEvent>
#include <QDesktopServices>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSignalBlocker>
#include <QStyle>
#include <QStyledItemDelegate>
#include <QPainter>
#include <QTableWidget>
#include <QTreeWidget>
#include <QUrl>
#include <QVBoxLayout>
#include <algorithm>

namespace programs {
namespace {
// Some platform styles draw an unchecked box almost black on a black base.
class Checks final : public QStyledItemDelegate {
 public:
  using QStyledItemDelegate::QStyledItemDelegate;
  void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override {
    QStyledItemDelegate::paint(painter,option,index);
    if (!index.data(Qt::CheckStateRole).isValid()) return;
    auto opt = option;
    initStyleOption(&opt,index);
    const auto* style = opt.widget ? opt.widget->style() : QApplication::style();
    const auto rect = style->subElementRect(QStyle::SE_ItemViewItemCheckIndicator,&opt,opt.widget);
    painter->save();
    painter->setPen(opt.palette.color(QPalette::Text));
    painter->setBrush(Qt::NoBrush);
    painter->drawRect(rect.adjusted(0,0,-1,-1));
    painter->restore();
  }
};
QString q(const std::string& s) { return QString::fromStdString(s); }
QString browse(QWidget* parent, const Hooks& hooks) {
  if (hooks.browse) return hooks.browse();
#ifdef Q_OS_WIN
  const auto filter = QStringLiteral("*.exe");
#else
  const auto filter = QStringLiteral("*");
#endif
  return QFileDialog::getOpenFileName(parent,Page::tr("Choose Application"),{},filter);
}
QStringList extensions() {
  QStringList result;
  for (const auto& item : am::file_types::registry) {
    auto key = QString::fromLatin1(item.id.data(),qsizetype(item.id.size()));
    if (!blocked("file." + key)) result << key;
  }
  return result;
}
bool samePath(QString a, QString b) {
#ifdef Q_OS_WIN
  return !QDir::fromNativeSeparators(a).compare(QDir::fromNativeSeparators(b),Qt::CaseInsensitive);
#else
  return a == b;
#endif
}
}  // namespace

app::Program assign(app::Applications& apps, const Match& match, bool main) {
  auto it = std::find_if(apps.programs.begin(),apps.programs.end(),
                         [&](const auto& item) { return samePath(q(item.path),match.path); });
  if (it == apps.programs.end()) {
    apps.programs.push_back({am::Uuid::v7().to_string(),match.name.toStdString(),match.path.toStdString()});
    it = apps.programs.end()-1;
  }
  for (const auto& type : match.types) {
    auto& ids = apps.assignments[type.toStdString()];
    if (main) {
      std::erase(ids,it->id);
      ids.insert(ids.begin(),it->id);
    } else if (std::find(ids.begin(),ids.end(),it->id) == ids.end()) ids.push_back(it->id);
  }
  return *it;
}

Picker::Picker(QWidget* parent, const Hooks& hooks, QString key, bool writable)
    : QDialog(parent), type(std::move(key)) {
  const bool choose = !type.isNull();
  setWindowTitle(choose ? tr("Choose Application") : tr("Installed Applications"));
  setObjectName("applicationPicker");
  resize(760,390);
  auto* layout = new QVBoxLayout(this);
  status = new QLabel(tr("Looking for installed applications…"));
  status->setWordWrap(true);
  layout->addWidget(status);
  table = new QTableWidget;
  table->setAccessibleName(windowTitle());
  table->setEditTriggers(QAbstractItemView::NoEditTriggers);
  table->setItemDelegate(new Checks(table));
  table->setSelectionBehavior(choose ? QAbstractItemView::SelectRows : QAbstractItemView::SelectItems);
  table->setSelectionMode(QAbstractItemView::SingleSelection);
  table->verticalHeader()->hide();
  layout->addWidget(table,1);
  auto* buttons = new QDialogButtonBox(QDialogButtonBox::Cancel);
  acceptButton = buttons->addButton(choose ? tr("Open") : tr("Add Selected"), QDialogButtonBox::AcceptRole);
  acceptButton->setEnabled(false);
  connect(buttons,&QDialogButtonBox::rejected,this,&QDialog::reject);
  connect(buttons,&QDialogButtonBox::accepted,this,&QDialog::accept);
  if (choose) {
    always = new QCheckBox(tr("Always use this application for .%1 files").arg(type));
    always->setEnabled(writable && !type.isEmpty());
    always->setVisible(!type.isEmpty());
    layout->addWidget(always);
    auto* manual = buttons->addButton(tr("Browse…"),QDialogButtonBox::ActionRole);
    connect(manual,&QPushButton::clicked,this,[this,hooks] {
      auto path = browse(this,hooks);
      if (path.isEmpty()) return;
      if (!executable(path)) {
        status->setText(tr("Choose an executable file."));
        return;
      }
      cancel.request_stop();
      populate({{QFileInfo(path).completeBaseName(),path,{type}}});
      table->selectRow(0);
    });
  }
  layout->addWidget(buttons);
  auto update = [this] { acceptButton->setEnabled(!selected().empty()); };
  connect(table,&QTableWidget::itemSelectionChanged,this,update);
  connect(table,&QTableWidget::itemChanged,this,update);
  connect(this,&QDialog::finished,this,[this] { cancel.request_stop(); });
  const auto token = cancel.get_token();
  QThreadPool::globalInstance()->start([self = QPointer<Picker>(this), token, key = type, search = hooks.search] {
    QList<Match> matches;
    try { matches = search ? search(key,token) : installed(key,token); } catch (...) {}
    QMetaObject::invokeMethod(qApp,[self,token,matches = std::move(matches)]() mutable {
      if (self && !token.stop_requested()) self->populate(std::move(matches));
    });
  });
}
Picker::~Picker() { cancel.request_stop(); }
bool Picker::remember() const { return always && always->isChecked(); }

void Picker::populate(QList<Match> matches) {
  const QSignalBlocker block(table);
  found = std::move(matches);
  status->setText(found.empty() ? tr("No applications found.") :
      always ? tr("Choose an application or browse for an executable.") : tr("Select file types for each application."));
  if (!always) {
    for (const auto& item : found)
      for (const auto& key : item.types)
        if (!columns.contains(key) && !blocked("file." + key)) columns << key;
  }
  QStringList labels{tr("Application")};
  for (const auto& key : columns) labels << key.toUpper();
  labels << tr("Location");
  table->clear();
  table->setColumnCount(int(labels.size()));
  table->setHorizontalHeaderLabels(labels);
  table->setRowCount(int(found.size()));
  for (int i = 0; i < found.size(); ++i) {
    const auto& item = found[i];
    table->setItem(i,0,new QTableWidgetItem(item.name));
    for (int j = 0; j < columns.size(); ++j) {
      auto* cell = new QTableWidgetItem;
      if (item.types.contains(columns[j])) {
        cell->setData(Qt::AccessibleTextRole,item.name + " " + labels[j+1]);
        cell->setCheckState(Qt::Unchecked);
      } else {
        cell->setText("—");
        cell->setFlags(Qt::NoItemFlags);
      }
      table->setItem(i,j+1,cell);
    }
    auto* path = new QTableWidgetItem(QDir::toNativeSeparators(item.path));
    path->setToolTip(path->text());
    table->setItem(i,table->columnCount()-1,path);
  }
  table->resizeColumnsToContents();
  table->horizontalHeader()->setStretchLastSection(true);
  acceptButton->setEnabled(false);
}

QList<Match> Picker::selected() const {
  QList<Match> result;
  if (always) {
    const int row = table->currentRow();
    if (row >= 0 && row < found.size() && table->selectionModel()->isRowSelected(row)) result << found[row];
  } else for (int i = 0; i < found.size(); ++i) {
    auto match = found[i];
    match.types.clear();
    for (int j = 0; j < columns.size(); ++j)
      if (table->item(i,j+1)->checkState() == Qt::Checked) match.types << columns[j];
    if (!match.types.empty()) result << match;
  }
  return result;
}

Types::Types(QWidget* parent, const app::Applications& apps, const std::string& id) : QDialog(parent) {
  setObjectName("applicationTypes");
  QMap<QString, QString> names;
  for (const auto& program : apps.programs) names.insert(q(program.id), q(program.name));
  const auto current = q(id);
  const auto name = names.value(current);
  setWindowTitle(name.isEmpty() ? tr("File Types") : tr("File Types: %1").arg(name));
  resize(420,480);
  auto* layout = new QVBoxLayout(this);
  rules::applySpacing(layout);
  list = new QTreeWidget;
  list->setAccessibleName(windowTitle());
  list->setMinimumWidth(rules::questionWidth - 2 * rules::margin);
  list->setHeaderLabels({tr("Can open"), tr("Use first")});
  list->header()->setSectionResizeMode(QHeaderView::Stretch);
  list->setRootIsDecorated(false);
  list->setAllColumnsShowFocus(false);
  list->setItemDelegate(new Checks(list));
  list->installEventFilter(this);
  list->viewport()->installEventFilter(this);
  layout->addWidget(list);
  // Store the proposed order on each row. Only the parent dialog can commit it.
  auto display = [this, names, current](QTreeWidgetItem* item, const QStringList& order) {
    QSignalBlocker block(list);
    item->setData(0, Qt::UserRole + 1, order);
    item->setCheckState(0, order.contains(current) ? Qt::Checked : Qt::Unchecked);
    const bool first = order.value(0) == current;
    item->setData(1, Qt::CheckStateRole, first ? QVariant(int(Qt::Checked)) : QVariant());
    item->setText(1, first ? QString() : names.value(order.value(0)));
    item->setToolTip(1, item->text(1));
    item->setData(1, Qt::AccessibleTextRole, tr("Use first for %1: %2")
                  .arg(item->text(0), names.value(order.value(0))));
  };
  auto add = [this, display](QString key, const QStringList& order) {
    auto* item = new QTreeWidgetItem(list, {key.toUpper()});
    item->setData(0, Qt::UserRole, key);
    display(item, order);
    return item;
  };
  auto keys = extensions();
  for (const auto& [key,ids] : apps.assignments)
    if (!keys.contains(q(key))) keys << q(key);
  QMap<QString, QStringList> orders;
  for (const auto& [key, ids] : apps.assignments)
    for (const auto& program : ids) orders[q(key)].append(q(program));
  for (bool selected : {true, false})
    for (const auto& key : keys)
      if (orders.value(key).contains(current) == selected) add(key, orders.value(key));
  connect(list, &QTreeWidget::itemChanged, this, [display, current](QTreeWidgetItem* item, int column) {
    auto order = item->data(0, Qt::UserRole + 1).toStringList();
    if (!column) {
      if (item->checkState(0) == Qt::Unchecked) order.removeAll(current);
      else if (!order.contains(current)) order.append(current);
    } else if (order.value(0) == current && item->checkState(1) == Qt::Unchecked) {
      order.move(0, order.size() - 1);
    }
    display(item, order);
  });
  replace = [this, display, name, current](QTreeWidgetItem* item) {
    auto order = item->data(0, Qt::UserRole + 1).toStringList();
    if (!rules::ask(this, "replaceFirst", tr("Change First Application"),
        tr("Use %1 first for %2 instead of %3?").arg(name, item->text(0), item->text(1)),
        tr("%1 will still be able to open these files.").arg(item->text(1)), tr("Replace"))) return;
    order.removeAll(current);
    order.prepend(current);
    display(item, order);
  };
  auto* row = new QHBoxLayout;
  auto* edit = new QLineEdit;
  edit->setPlaceholderText(tr("Other extension"));
  edit->setAccessibleName(edit->placeholderText());
  row->addWidget(edit);
  auto* button = new QPushButton(tr("Add"));
  row->addWidget(button);
  layout->addLayout(row);
  connect(button,&QPushButton::clicked,this,[=,this] {
    const auto key = q(app::application_type(edit->text().trimmed().toStdString()));
    if (key.isEmpty() || blocked("file." + key)) {
      edit->selectAll();
      edit->setFocus();
      return;
    }
    auto items = list->findItems(key.toUpper(),Qt::MatchExactly);
    auto* item = items.empty() ? add(key,{}) : items.front();
    item->setCheckState(0,Qt::Checked);
    list->setCurrentItem(item);
    edit->clear();
  });
  auto* box = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
  layout->addWidget(box);
  button->setAutoDefault(false);
  box->button(QDialogButtonBox::Ok)->setDefault(true);
  list->setCurrentItem(list->topLevelItem(0));
  list->setFocus();
  connect(box,&QDialogButtonBox::accepted,this,&QDialog::accept);
  connect(box,&QDialogButtonBox::rejected,this,&QDialog::reject);
}

bool Types::eventFilter(QObject* obj, QEvent* event) {
  if (obj == list->viewport() && event->type() == QEvent::MouseButtonPress) {
    auto* mouse = static_cast<QMouseEvent*>(event);
    const auto index = list->indexAt(mouse->position().toPoint());
    if (mouse->button() == Qt::LeftButton && index.column() == 1 && !index.data().toString().isEmpty()) {
      list->setCurrentIndex(index);
      replace(list->currentItem());
      return true;
    }
  }
  if (obj == list && event->type() == QEvent::KeyPress && list->currentColumn() == 1 &&
      static_cast<QKeyEvent*>(event)->key() == Qt::Key_Space && list->currentItem() &&
      !list->currentItem()->text(1).isEmpty()) {
    replace(list->currentItem());
    return true;
  }
  return QDialog::eventFilter(obj, event);
}

void Types::apply(app::Applications& apps, const std::string&) {
  for (int i = 0; i < list->topLevelItemCount(); ++i) {
    auto* item = list->topLevelItem(i);
    const auto key = item->data(0, Qt::UserRole).toString().toStdString();
    auto& ids = apps.assignments[key];
    ids.clear();
    for (const auto& program : item->data(0, Qt::UserRole + 1).toStringList()) ids.push_back(program.toStdString());
    if (ids.empty()) apps.assignments.erase(key);
  }
}

Page::Page(MainWindow* host, bool canEdit)
    : data(host->config.data.applications), window(host), editable(canEdit) {
  setWindowTitle(tr("Applications"));
  auto* layout = new QVBoxLayout(this);
  rules::applySpacing(layout);
  table = new QTreeWidget;
  table->setAccessibleName(windowTitle());
  table->setRootIsDecorated(false);
  table->setHeaderLabels({tr("Application"), tr("Opens")});
  table->header()->setSectionResizeMode(QHeaderView::Stretch);
  table->setTextElideMode(Qt::ElideMiddle);
  table->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  table->setMinimumHeight(table->fontMetrics().height()*4);
  layout->addWidget(table,1);
  auto* controls = new QHBoxLayout;
  controls->setObjectName("programControls");
  layout->addLayout(controls);
  auto button = [&](QString text, QString id) {
    auto* b = new QPushButton(text);
    b->setObjectName(id);
    b->setEnabled(editable);
    controls->addWidget(b);
    return b;
  };
  auto* find = button(tr("Find Installed…"),"findInstalled");
#ifndef Q_OS_WIN
  find->setVisible(bool(host->options.programHooks.search));
#endif
  auto* add = button(tr("Add Application…"),"addApplication");
  types = button(tr("File Types…"),"fileTypes");
  remove = button(tr("Remove"),"removeApplication");
  controls->addStretch();
  if (!editable) layout->addWidget(new QLabel(tr("Applications are read-only.")));
  else if (host->config.problems.contains(File::applications))
    layout->addWidget(new QLabel(tr("Cannot read applications.toml. Automatic opening is disabled.")));
  connect(table,&QTreeWidget::currentItemChanged,this,[this](QTreeWidgetItem* item) {
    remove->setEnabled(editable && item);
    types->setEnabled(editable && item);
  });
  connect(find,&QPushButton::clicked,this,[this] {
    Picker dialog(this,window->options.programHooks);
    if (!dialog.exec()) return;
    for (const auto& match : dialog.selected()) assign(data,match,false);
    refresh(int(data.programs.size())-1);
    emit changed();
  });
  connect(add,&QPushButton::clicked,this,[this] {
    const auto path = browse(this,window->options.programHooks);
    if (path.isEmpty() || !executable(path)) return;
    auto next = data;
    const auto program = assign(next,{QFileInfo(path).completeBaseName(),path,{}},false);
    Types dialog(this,next,program.id);
    if (!dialog.exec()) return;
    dialog.apply(next,program.id);
    data = std::move(next);
    refresh(int(data.programs.size())-1);
    emit changed();
  });
  connect(types,&QPushButton::clicked,this,[this] {
    const int row = table->indexOfTopLevelItem(table->currentItem());
    if (row < 0) return;
    const auto id = data.programs[row].id;
    Types dialog(this,data,id);
    if (!dialog.exec()) return;
    dialog.apply(data,id);
    refresh(row);
    emit changed();
  });
  connect(remove,&QPushButton::clicked,this,[this] {
    const int row = table->indexOfTopLevelItem(table->currentItem());
    if (row < 0) return;
    for (auto& [key,ids] : data.assignments) std::erase(ids,data.programs[row].id);
    std::erase_if(data.assignments,[](const auto& pair) { return pair.second.empty(); });
    data.programs.erase(data.programs.begin()+row);
    refresh(row);
    emit changed();
  });
  auto* empty = rules::emptyHint(table->viewport(), find->isHidden()
      ? tr("No applications yet. Choose Add Application…")
      : tr("No applications yet. Choose Find Installed… or Add Application…"));
  empty->setObjectName("emptyApplications");
  refresh(0);
  rules::addSection(layout, tr("Files opened in other applications"));
  summary = new QVBoxLayout;
  layout->addLayout(summary);
  auto* footer = new QHBoxLayout;
  usage = new QLabel(tr("Checking temporary copies…"));
  usage->setWordWrap(true);
  footer->addWidget(usage,1);
  auto* folder = new QPushButton(tr("Open Folder"));
  footer->addWidget(folder);
  summary->addLayout(footer);
  const auto state = app::default_state_dir(host->options.executableDir.toStdU16String(),host->options.configDir.toStdU16String());
  folder->setEnabled(false);
  if (!state) {
    usage->setText(tr("Working copy folder unavailable."));
    return;
  }
  const auto root = QString::fromStdU16String((*state / "open/files").u16string());
  connect(folder,&QPushButton::clicked,this,[this,root] {
    auto& hook = window->options.programHooks.system;
    if (hook) hook(root);
    else QDesktopServices::openUrl(QUrl::fromLocalFile(root));
  });
  host->workingCopies->showSummary(this,folder);
}

void Page::refresh(int index) {
  table->clear();
  table->findChild<QLabel*>("emptyApplications")->setVisible(data.programs.empty());
  types->setEnabled(false);
  remove->setEnabled(false);
  int row = 0;
  for (const auto& item : data.programs) {
    QStringList labels;
    for (const auto& [key,ids] : data.assignments)
      if (std::find(ids.begin(),ids.end(),item.id) != ids.end())
        labels << q(key).toUpper();
    const auto path = QDir::toNativeSeparators(q(item.path));
    auto* entry = new QTreeWidgetItem(table,{q(item.name) + "\n" + path, labels.join(", ")});
    entry->setIcon(0,style()->standardIcon(QStyle::SP_ComputerIcon));
    entry->setToolTip(1,entry->text(1));
    entry->setToolTip(0, entry->text(0));
    if (!executable(q(item.path))) {
      entry->setIcon(0, style()->standardIcon(QStyle::SP_MessageBoxWarning));
      entry->setText(0, tr("%1 (not found)").arg(q(item.name)) + "\n" + path);
      auto* retry = new QPushButton(tr("Find Again…"));
      retry->setToolTip(path);
      retry->setEnabled(editable);
      auto* actions = new QWidget;
      auto* column = new QVBoxLayout(actions);
      column->setContentsMargins(0, 0, 0, 0);
      auto* typesLabel = new QLabel(entry->text(1));
      typesLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
      typesLabel->setToolTip(entry->text(1));
      column->addWidget(typesLabel);
      column->addWidget(retry, 0, Qt::AlignLeft);
      entry->setText(1, {});
      table->setItemWidget(entry, 1, actions);
      connect(retry,&QPushButton::clicked,this,[this,row] {
        const auto replacement = browse(this,window->options.programHooks);
        if (!executable(replacement)) return;
        data.programs[row].path = replacement.toStdString();
        refresh(row);
        emit changed();
      });
    }
    ++row;
  }
  if (row) table->setCurrentItem(table->topLevelItem((std::min)(index,row-1)));
}
}  // namespace programs
