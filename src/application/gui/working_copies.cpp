#include "working_copies.hpp"
#include "file_drag.hpp"
#include "window.hpp"
#include "catalog.hpp"
#include "file_actions.hpp"
#include "inspector.hpp"
#include "job_center.hpp"
#include "translations.hpp"
#include "am/application/window_owner.hpp"
#include <QApplication>
#include <QLabel>
#include <QDir>
#include <QFileInfo>
#include <QGridLayout>
#include <QLineEdit>
#include <QScrollArea>
#include <QPushButton>
#include <QVBoxLayout>
#include <QToolButton>
#include <QMenu>
#include <QTimer>
#include <algorithm>

namespace cp = am::application::copies;
namespace {
QString q(const std::string& s) { return QString::fromStdString(s); }
QString key(const cp::Copy& item, const cp::File& file) {
  return q(item.id + "/" + file.sha256 + "/" + file.relative);
}
bool same(const cp::Copy& known, const cp::Copy& meta) {
  return known.id == meta.id && !known.issue && known.base.sha256 == meta.base.sha256 &&
         known.revision == meta.revision && known.pending_job == meta.pending_job &&
         known.files.size() == meta.files.size() &&
         std::equal(known.files.begin(),known.files.end(),meta.files.begin(),[](const auto& a,const auto& b) {
           return a.relative == b.relative && a.role == b.role && a.identity == b.identity;
         });
}
}

WorkingCopies::WorkingCopies(MainWindow* host) : QObject(host), w(host) {
  connect(w,&MainWindow::initialized,this,[this] {
    auto state = app::default_state_dir(w->options.executableDir.toStdU16String(),w->options.configDir.toStdU16String());
    if (!state) return;
    options.state = *state;
    options.safe_mode = w->options.safe;
    rescan(true,{},{});
  });
  connect(w,&MainWindow::libraryReady,this,[this] { scan(); });
  connect(qApp,&QGuiApplication::applicationStateChanged,this,[this](Qt::ApplicationState state) {
    if (state == Qt::ApplicationActive) scan();
  });
}

void WorkingCopies::stop() {
  if (dragging) dragging->cancelDrag();
  cancel.request_stop();
  w->copyQueue.clear();
  w->copyQueue.waitForDone();
  cancel = std::stop_source{};
  scanning = again = false;
  checks.clear();
  busy.clear();
}

bool WorkingCopies::current(quint64 epoch) const {
  return !w->closed && !w->finishing && w->generation == epoch;
}
void WorkingCopies::jobsChanged() {
  if (options.safe_mode || !w->jobsWindow->writable()) return;
  for (const auto& state : states) {
    if (state.uncertain || state.copy.pending_job.empty() || q(state.copy.asset.library_id) != w->libraryId) continue;
    const auto& rows = w->jobsWindow->rows.entries;
    auto it = rows.constFind(q(state.copy.pending_job));
    if (it == rows.end() || job_finished(it->job.state)) {
      scan();
      break;
    }
  }
}
void WorkingCopies::scan(QString asset, QString library) {
  rescan(false,asset,library);
}
void WorkingCopies::rescan(bool startup, QString asset, QString library) {
  if (options.state.empty() || w->closed || w->finishing) return;
  if (!asset.isEmpty()) checks.append({asset,library});
  if (scanning) { again = true; return; }
  scanning = true;
  const auto forced = std::exchange(checks,{});
  auto owner = !options.safe_mode && w->jobsWindow->writable() ? w->owner : nullptr;
  const auto epoch = w->generation;
  w->copyQueue.start([this,epoch,owner,startup,forced,root = w->libraryPath.toStdU16String(),previous = states,token = cancel.get_token()] {
    QList<State> output;
    if (startup && !options.safe_mode && !token.stop_requested()) (void)cp::cleanup(options,token);
    auto records = cp::list(options);
    if (records) for (auto& item : *records) {
      if (token.stop_requested()) return;
      auto& value = output.emplaceBack();
      if (item.issue || item.phase != "ready") {
        value.copy = item;
        continue;
      }
      bool resolved = false;
      if (owner && item.asset.library_id == owner->library_id() &&
          (!item.pending_job.empty() || item.library_root != std::filesystem::path(root))) {
        auto reconciled = owner->write([&](am::catalog::Catalog& catalog) -> am::Result<void> {
          auto result = cp::reconcile(options,catalog,item.id);
          if (!result) return result.error();
          resolved = !item.pending_job.empty() && result->pending_job.empty();
          item = std::move(*result);
          return {};
        });
        if (!reconciled) {
          value.uncertain = reconciled.error().message_id == "am.files.uncertain";
          value.error = guiMessage(reconciled.error());
        }
      }
      const bool force = forced.contains({q(item.asset.asset_id),q(item.asset.library_id)});
      auto info = cp::inspect(options,item.id,cp::Scan::metadata,token);
      if (info) {
        const auto old = std::find_if(previous.begin(),previous.end(),[&](const State& s) { return same(s.copy,*info); });
        if (!force && !resolved && old != previous.end()) {
          info->files = old->copy.files;
        } else if (force || resolved || std::any_of(info->files.begin(),info->files.end(),[](const auto& f) { return f.changed; })) {
          info = cp::inspect(options,item.id,cp::Scan::full,token);
        }
      }
      if (info) value.copy = std::move(*info);
      else {
        value.copy = item;
        value.copy.issue = info.error();
        value.error = guiMessage(info.error());
      }
    }
    QMetaObject::invokeMethod(this,[this,epoch,token,ok = bool(records),output = std::move(output),forced,
                                    hadOwner = bool(owner)] {
      if (token.stop_requested()) return;
      scanning = false;
      if (current(epoch)) {
        if (!ok) w->warn(tr("Cannot check working copies. Try Check Now again."));
        else {
          QSet<QString> keep;
          for (const auto& state : output) {
            const auto& item = state.copy;
            if (forced.contains({q(item.asset.asset_id),q(item.asset.library_id)})) continue;
            for (const auto& file : item.files)
              if (file.changed && hidden.contains(key(item,file))) keep.insert(key(item,file));
          }
          hidden = std::move(keep);
          states = output;
          emit refreshed();
          for (const auto& entry : states) {
            if (entry.uncertain || !entry.error.isEmpty() || entry.copy.pending_job.empty() ||
                q(entry.copy.asset.library_id) != w->libraryId || !w->jobsWindow->writable()) continue;
            const auto& rows = w->jobsWindow->rows.entries;
            auto it = rows.constFind(q(entry.copy.pending_job));
            if ((!hadOwner && w->owner && !options.safe_mode) || (it != rows.end() && job_finished(it->job.state))) again = true;
          }
        }
      }
      if (std::exchange(again,false)) scan();
    });
  });
}

bool WorkingCopies::available(Inspector* pane, bool file) const {
  if (w->closed || w->finishing || options.state.empty() || !pane || pane->data.empty() ||
      pane->row < 0 || pane->row >= w->catalog->model->rowCount()) return false;
  if (!file) return true;
  return !options.safe_mode && pane->singleFileHint().isEmpty();
}
void WorkingCopies::check(Inspector* pane) {
  if (available(pane,false)) scan(q(pane->data.at("asset").at("id")),q(pane->data.at("library_id")));
}
QString WorkingCopies::programName(const Copy& item) const {
  for (const auto& program : w->config.data.applications.programs)
    if (program.id == item.application_id) return q(program.name);
  return temporary.value(q(item.application_id),tr("another application"));
}

void WorkingCopies::showSummary(programs::Page* page, QPushButton* folder) {
  connect(this,&WorkingCopies::refreshed,page,[this,page,folder] { refreshSummary(page,folder); });
  refreshSummary(page,folder);
  scan();
}

QWidget* WorkingCopies::reference(QString label, QString value) {
  auto* row = new QWidget;
  auto* bar = new QHBoxLayout(row);
  bar->setContentsMargins(0,0,0,0);
  bar->addWidget(new QLabel(label));
  auto* field = new QLineEdit(value);
  field->setReadOnly(true);
  field->setAccessibleName(label);
  field->setCursorPosition(0);
  field->setToolTip(value);
  bar->addWidget(field,1);
  return row;
}

void WorkingCopies::refreshSummary(programs::Page* page, QPushButton* folder) {
  quint64 bytes = 0;
  int edits = 0, unknown = 0;
  folder->setEnabled(!options.safe_mode && !states.empty());
  auto* area = page->summary;
  while (area->count() > 1) {
    auto* widget = area->itemAt(0)->widget();
    area->removeWidget(widget);
    widget->hide();
    widget->deleteLater();
  }
  auto* entries = new QWidget;
  auto* list = new QVBoxLayout(entries);
  list->setContentsMargins(0,0,0,0);
  for (const auto& state : states) {
    const auto& item = state.copy;
    if (item.issue || item.phase != "ready") ++unknown;
    else {
      bool edit = false;
      for (const auto& file : item.files) {
        bytes += file.identity.size;
        edit |= file.changed;
      }
      if (edit) ++edits;
    }
    if (item.pending_job.empty() && !item.issue && item.phase == "ready") continue;
    auto* text = new QLabel;
    text->setTextFormat(Qt::PlainText);
    text->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    text->setWordWrap(true);
    text->setText(item.pending_job.empty() ? tr("Unverified working folder") : pendingText(state));
    list->addWidget(text);
    list->addWidget(item.pending_job.empty() ? reference(tr("Folder"),q(item.id)) :
                    reference(tr("Job ID"),q(item.pending_job)));
    if (!canClear(state)) continue;
    auto* clear = new QPushButton(tr("Clear Pending Return…"));
    connect(clear,&QPushButton::clicked,page,[this,page,item] { confirm(page,item,{},"clear"); });
    list->addWidget(clear);
  }
  if (list->count()) {
    auto* view = new QScrollArea;
    view->setAccessibleName(tr("Working copies"));
    view->setWidgetResizable(true);
    view->setWidget(entries);
    area->insertWidget(0,view,1);
  } else delete entries;
  const auto count = qsizetype(states.size()) - unknown;
  auto text = !count ? unknown ? QString() : tr("No temporary copies.") : count == 1 ? tr("1 temporary copy, %1.").arg(dataSizeText(double(bytes))) :
                           tr("%1 temporary copies, %2.").arg(count).arg(dataSizeText(double(bytes)));
  if (edits) text += " " + (edits == 1 ? tr("1 has changes.") : tr("%1 have changes.").arg(edits));
  if (unknown) text += " " + tr("Unverified folders: %1.").arg(unknown);
  page->usage->setText(text.trimmed());
}

bool WorkingCopies::canClear(const State& state) const {
  const auto& item = state.copy;
  if (!state.uncertain || options.safe_mode || busy.contains(q(item.id)) ||
      q(item.asset.library_id) != w->libraryId || !w->jobsWindow->writable()) return false;
  const auto& rows = w->jobsWindow->rows.entries;
  auto it = rows.constFind(q(item.pending_job));
  return it == rows.end() || job_finished(it->job.state);
}
QString WorkingCopies::pendingText(const State& state) const {
  const auto& item = state.copy;
  auto label = state.uncertain ? tr("Return status unknown") : tr("Return pending");
  label += tr(" — %1 %2.").arg(item.pending_action == "add" ? tr("Add") : tr("Replace"),q(item.pending_path));
  for (const auto& file : item.files)
    if (file.role == "main" && file.relative != item.pending_path)
      label += " " + tr("Working copy of %1.").arg(q(file.relative));
  if (q(item.asset.library_id) != w->libraryId || !w->jobsWindow->writable())
    label += " " + tr("Open the original library with write access to check this return.");
  else if (!state.error.isEmpty() && !state.uncertain) label += " " + state.error;
  return label;
}

void WorkingCopies::showStatus(Inspector* pane) {
  auto* area = pane->copyBanner;
  if (!available(pane,false)) { area->hide(); return; }
  const auto& row = w->catalog->model->row(pane->row);
  const auto root = row.root.isEmpty() ? w->libraryPath : row.root;
  const State* shown = nullptr;
  const State* problem = nullptr;
  FileInfo edit;
  QSet<QString> changed;
  for (const auto& state : states) {
    const auto& item = state.copy;
    if (q(item.asset.asset_id) != row.id || q(item.asset.library_id) != row.library ||
        QDir(QString::fromStdU16String(item.library_root.u16string())) != QDir(root)) continue;
    if (!problem && (!item.pending_job.empty() || item.issue)) problem = &state;
    if (item.issue || item.phase != "ready") continue;
    for (const auto& file : item.files) {
      if (!file.changed || file.sha256.empty()) continue;
      changed.insert(q(item.base.file_id));
      if (!shown && item.pending_job.empty() && !hidden.contains(key(item,file))) {
        shown = &state;
        edit = file;
      }
    }
  }
  auto* list = pane->files;
  for (int i = 0; i < list->topLevelItemCount(); ++i) {
    auto* line = list->topLevelItem(i);
    const auto id = line->data(0,Qt::UserRole+1).toString();
    line->setText(3,changed.contains(id) ? tr("Edited copy") : QString{});
  }
  list->setColumnHidden(3,changed.empty());
  if (!shown) shown = problem;
  if (!shown) { area->hide(); return; }

  const auto& item = shown->copy;
  const bool pending = !item.pending_job.empty();
  const bool idle = !busy.contains(q(item.id));
  const bool main = edit.role == "main";
  QString why = w->fileActions->reason(pane);
  QString text;
  bool conflict = false;
  if (pending) text = pendingText(*shown);
  else if (item.issue) text = tr("Cannot check the working copy. Wait for saving to finish and try Check Now.");
  else {
    text = tr("%1 was changed in %2.").arg(q(edit.relative),programName(item));
    const auto index = pane->fileIndexById(q(item.base.file_id));
    if (main) {
      conflict = index < 0;
      if (!conflict) {
        const auto& original = pane->data.at("files").at(index);
        conflict = original.at("sha256") != item.base.sha256 ||
            QFileInfo(q(original.at("original_name"))).suffix().compare(QFileInfo(q(edit.relative)).suffix(),Qt::CaseInsensitive);
      }
      if (conflict) text += " " + tr("The original was changed or removed. You can only add a new file.");
    }
    if (!why.isEmpty()) text += " " + why;
  }
  // Preserve keyboard focus when a poll or a quick scan returns the same result.
  const auto signature = QStringList{key(item,edit),text,q(item.pending_job),QString::number(canClear(*shown)),
                                     QString::number(idle),row.title};
  if (area->property("notice").toStringList() == signature) { area->show(); return; }
  area->setProperty("notice",signature);
  auto* layout = static_cast<QGridLayout*>(area->layout());
  if (!layout) {
    layout = new QGridLayout(area);
    layout->setContentsMargins(5,4,5,4);
    layout->setSpacing(4);
  }
  while (auto* entry = layout->takeAt(0)) {
    auto* widget = entry->widget();
    widget->hide();
    widget->deleteLater();
    delete entry;
  }
  auto* label = new QLabel;
  label->setObjectName("copyNotice");
  label->setTextFormat(Qt::PlainText);
  label->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
  label->setWordWrap(true);
  label->setText(text);
  layout->addWidget(label,0,0,1,2);
  if (pending) layout->addWidget(reference(tr("Job ID"),q(item.pending_job)),1,0,1,2);
  int n = pending ? 2 : 0;
  auto button = [&](QString name, QString caption, bool enabled, auto fn) {
    auto* b = new QPushButton(caption);
    b->setObjectName(name);
    b->setAccessibleDescription(text);
    b->setEnabled(enabled);
    connect(b,&QPushButton::clicked,pane,fn);
    layout->addWidget(b,1+n/2,n%2);
    ++n;
  };
  if (pending) {
    button("copyJobs",tr("Job Center"),q(item.asset.library_id) == w->libraryId,[this] { w->showJobs(); });
    if (canClear(*shown))
      button("clearReturn",tr("Clear Pending Return…"),true,[this,area,item] { confirm(area->window(),item,{},"clear"); });
  } else if (!item.issue) {
    auto choose = [this,area,item,edit,title = row.title](QString action) {
      return [this,area,item,edit,title,action] { confirm(area->window(),item,edit,action,title); };
    };
    if (main) button("replaceCopy",tr("Replace in Asset…"),idle && why.isEmpty() && !conflict,choose("replace"));
    button("addCopy",tr("Add as New File…"),idle && why.isEmpty(),choose("add"));
    button("discardCopy",tr("Discard Changes…"),idle && !options.safe_mode,choose("discard"));
  }
  if (pending || item.issue) {
    button("checkCopy",tr("Check Now"),true,[this,pane] { check(pane); });
  } else {
    button("laterCopy",tr("Not Now"),idle,[this,id = key(item,edit)] {
      hidden.insert(id);
      emit refreshed();
    });
  }
  area->show();
}
