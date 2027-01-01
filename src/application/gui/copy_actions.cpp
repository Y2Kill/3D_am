#include "icons.hpp"
#include "window_rules.hpp"
#include "working_copies.hpp"
#include "window.hpp"
#include "catalog.hpp"
#include "file_actions.hpp"
#include "inspector.hpp"
#include "job_center.hpp"
#include "translations.hpp"
#include "am/application/window_owner.hpp"
#include "am/foundation/uuid.hpp"
#include <QFileInfo>
#include <QMenu>
#include <QVBoxLayout>
#include <algorithm>

namespace cp = am::application::copies;
namespace {
QString q(const std::string& s) { return QString::fromStdString(s); }
std::string typeOf(const QString& name) {
  return app::application_type(QFileInfo(name).suffix().toStdString());
}
QString message(const am::Error& error) {
  if (error.message_id == "am.app.unsafe_extract_path")
    return WorkingCopies::tr("This file or a reference in it is unsafe. Use Export instead.");
  if (error.code == am::Errc::locked)
    return WorkingCopies::tr("The working copy is busy. Wait for saving to finish and try again.");
  return guiMessage(error);
}
}

void WorkingCopies::menu(Inspector* pane, QMenu* popup, QString file) {
  const auto& item = pane->data.at("files").at(pane->fileIndexById(file));
  auto* action = popup->addAction(icons::command("asset.open_copy"), tr("Open"),pane,[this,pane,file] { open(pane,file); });
  action->setObjectName("asset.open_copy");
  action->setShortcut(w->actions.at("asset.open_copy")->shortcut());
  auto* choices = popup->addMenu(tr("Open With"));
  if (options.safe_mode) {
    action->setEnabled(false);
    choices->setEnabled(false);
    action->setToolTip(tr("Opening files is disabled in safe mode."));
    return;
  }
  const auto& apps = w->config.data.applications;
  const auto it = apps.assignments.find(typeOf(q(item.at("original_name"))));
  auto add = [&](QString name, QString id) {
    return choices->addAction(name,pane,[this,pane,file,id] { open(pane,file,id); });
  };
  if (it != apps.assignments.end()) {
    for (const auto& id : it->second) {
      auto p = std::find_if(apps.programs.begin(),apps.programs.end(),[&](const auto& a) { return a.id == id; });
      if (p == apps.programs.end()) continue;
      auto name = q(p->name).replace("&","&&");
      const bool main = id == it->second.front();
      auto* choice = add(main ? tr("%1 (main)").arg(name) : name,q(id));
      auto font = choice->font();
      font.setBold(main);
      choice->setFont(font);
    }
    choices->addSeparator();
  }
  add(tr("Default Application"),"default");
  add(tr("Choose Application…"),"choose");
}

void WorkingCopies::open(Inspector* pane, QString file, QString program) {
  if (!available(pane,false) || options.safe_mode) return;
  if (file.isEmpty()) {
    if (!available(pane,true)) return;
    file = pane->files->currentItem()->data(0,Qt::UserRole+1).toString();
  }
  const int index = pane->fileIndexById(file);
  if (index < 0) return;
  const auto& f = pane->data.at("files").at(index);
  const auto& row = w->catalog->model->row(pane->row);
  Request request{row.library,row.root.isEmpty() ? w->libraryPath : row.root,
                  q(pane->data.at("asset").at("id")),file,q(f.at("original_name")),{},{},
                  f.at("sha256").get<std::string>(),w->generation};
  if (row.id != request.asset || row.library != q(pane->data.at("library_id"))) return;
  if (programs::blocked(request.original))
    return w->warn(tr("This file type cannot be opened safely. Use Export instead."));
  auto& apps = w->config.data.applications;
  const auto type = typeOf(request.original);
  const bool invalid = w->config.problems.contains(File::applications);
  if (program.isEmpty()) {
    if (invalid) return w->warn(tr("Application settings cannot be read. Check Settings → Applications or use Open With."));
    auto it = apps.assignments.find(type);
    program = it == apps.assignments.end() || it->second.empty() ? "default" : q(it->second.front());
  }
  if (program == "choose") {
    auto* picker = new programs::Picker(pane->files->window(),w->options.programHooks,
        type.empty() ? QStringLiteral("") : q(type),!invalid && w->config.canSave(File::applications));
    picker->setAttribute(Qt::WA_DeleteOnClose);
    connect(picker,&QDialog::accepted,pane,[this,picker,request,type]() mutable {
      if (!current(request.epoch) || picker->selected().empty()) return;
      auto match = picker->selected().front();
      request.program = match.path;
      if (picker->remember()) {
        match.types = {q(type)};
        request.id = q(programs::assign(w->config.data.applications,match,true).id);
        w->save(File::applications);
      } else {
        request.id = q(am::Uuid::v4().to_string());
        temporary.insert(request.id,match.name);
      }
      issue(request);
    });
    picker->open();
    return;
  }
  if (program != "default") {
    auto it = std::find_if(apps.programs.begin(),apps.programs.end(),[&](const auto& a) { return q(a.id) == program; });
    if (it == apps.programs.end() || it->path.empty())
      return w->warn(tr("Application not found. Check Settings → Applications."));
    request.program = q(it->path);
    request.id = program;
  }
  issue(request);
}

void WorkingCopies::issue(Request request, bool warned, QString warningHash) {
  if (!current(request.epoch) || options.safe_mode) return;
  w->copyQueue.start([this,request,warned,warningHash,hook = w->options.programHooks.system,token = cancel.get_token()] {
    using programs::Launch;
    if (!request.program.isEmpty() && !programs::executable(request.program)) {
      QMetaObject::invokeMethod(this,[this,request,token] {
        if (!token.stop_requested() && current(request.epoch))
          w->warn(tr("Application not found. Use Find Installed in Settings → Applications."));
      });
      return;
    }
    am::library::OpenOptions flags;
    flags.mode = am::library::Mode::read_only;
    auto lib = am::library::Library::open(request.root.toStdU16String(),flags);
    auto result = lib ? cp::open(options,*lib,{request.library.toStdString(),request.asset.toStdString()},
        {request.file.toStdString(),request.sha},request.id.toStdString(),token) : am::Result<Copy>(lib.error());
    if (token.stop_requested()) return;
    QString error, hash;
    auto status = Launch::changed;
    bool conflict = false, missing = false;
    if (!result) error = message(result.error());
    else if (result->issue) error = message(*result->issue);
    else for (const auto& file : result->files) {
      if (file.role != "main") continue;
      hash = q(file.sha256);
      conflict = result->conflict;
      missing = !result->warnings.empty();
      if (!warningHash.isEmpty() && hash != warningHash) break;
      const auto path = result->directory / q(file.relative).toStdU16String();
      status = programs::launch(request.program,request.original,QString::fromStdU16String(path.u16string()),
                                file.identity,warned,hook);
      break;
    }
    QMetaObject::invokeMethod(this,[this,request,token,status,error,hash,conflict,missing] {
      if (token.stop_requested() || !current(request.epoch)) return;
      scan();
      if (!error.isEmpty()) return w->warn(error);
      switch (status) {
        case Launch::started:
          if (conflict) w->warn(tr("Opened the existing working copy. The original file has changed in the asset."));
          if (missing) w->warn(tr("Some referenced files are missing or unsafe. The application may show an incomplete model."));
          return;
        case Launch::blocked: return w->warn(tr("This file cannot be opened safely. Use Export instead."));
        case Launch::missing: return w->warn(tr("Application not found. Use Find Installed in Settings → Applications."));
        case Launch::changed: return w->warn(tr("The working copy changed while opening. Check it and try again."));
        case Launch::failed: return w->warn(tr("Could not open this file. Choose another application."));
        case Launch::warning: break;
      }
      QString program = temporary.value(request.id);
      for (const auto& app : w->config.data.applications.programs)
        if (request.id == q(app.id)) program = q(app.name);
      const auto prompt = program.isEmpty() ? tr("Open “%1” in the selected application?").arg(request.original)
                                             : tr("Open “%1” in “%2”?").arg(request.original, program);
      auto* dialog = FileActions::confirmation(w,tr("Open File"),prompt,
          {tr("This file contains executable code. Only open it if you trust its source."),tr("SHA-256: %1").arg(hash)},tr("Open"));
      connect(dialog,&QDialog::accepted,this,[this,request,hash] { issue(request,true,hash); });
      dialog->open();
    });
  });
}

void WorkingCopies::confirm(QWidget* parent, Copy item, FileInfo file, QString action, QString title) {
  if (options.safe_mode || busy.contains(q(item.id)) || !current(w->generation)) return;
  if (action == "replace" || action == "add") {
    if (q(item.asset.library_id) != w->libraryId || !w->jobsWindow->writable()) return;
    submit(parent,{item.id,file.relative,file.sha256,action == "replace" ? cp::Action::replace : cp::Action::add},
           title,q(item.asset.asset_id));
    return;
  }
  const bool clear = action == "clear";
  auto* dialog = clear ?
    FileActions::confirmation(parent,tr("Clear Pending Return"),tr("Clear the pending return for “%1”?").arg(q(item.pending_path)),
      {tr("First check whether the file is already in the asset. Your edit will stay in place. This does not cancel or repeat the job.")},
      tr("Clear Pending Return")) :
    FileActions::confirmation(parent,tr("Discard Changes"),tr("Delete the working file “%1”?").arg(q(file.relative)),
      {tr("This cannot be undone. The asset will not change."),tr("SHA-256: %1").arg(q(file.sha256))},tr("Discard Changes"));
  if (clear) {
    auto* layout = static_cast<QVBoxLayout*>(dialog->layout());
    auto* button = new QPushButton(tr("Details"));
    button->setAutoDefault(false);
    button->setCheckable(true);
    auto* details = reference(tr("Job ID"), q(item.pending_job));
    details->hide();
    layout->insertWidget(1, button, 0, Qt::AlignLeft);
    layout->insertWidget(2, details);
    connect(button, &QPushButton::toggled, dialog, [dialog, details](bool visible) {
      details->setVisible(visible);
      rules::sizeToContents(*dialog, rules::questionWidth);
    });
    rules::sizeToContents(*dialog, rules::questionWidth);
  }
  connect(dialog,&QDialog::accepted,this,[this,item,file,clear,epoch = w->generation] {
    if (!current(epoch) || busy.contains(q(item.id))) return;
    if (clear && std::none_of(states.begin(),states.end(),[&](const State& state) {
          return state.copy.id == item.id && state.copy.pending_job == item.pending_job && canClear(state);
        })) return;
    busy.insert(q(item.id));
    emit refreshed();
    w->copyQueue.start([this,item,file,clear,epoch,token = cancel.get_token()] {
      QString error;
      if (token.stop_requested()) return;
      if (clear) {
        auto done = cp::clear_pending(options,item.id,item.pending_job,true);
        if (!done) error = message(done.error());
      } else {
        auto done = cp::discard(options,item.id,file.relative,file.sha256,token);
        if (!done) error = message(done.error());
      }
      QMetaObject::invokeMethod(this,[this,epoch,token,error,item] {
        if (token.stop_requested()) return;
        busy.remove(q(item.id));
        if (!current(epoch)) return;
        if (!error.isEmpty()) w->warn(error);
        scan(q(item.asset.asset_id),q(item.asset.library_id));
      });
    });
  });
  dialog->open();
}

void WorkingCopies::submit(QWidget* parent, Return r, QString title, QString asset) {
  if (!w->owner || !w->jobsWindow->writable() || busy.contains(q(r.id)) || options.safe_mode) return;
  busy.insert(q(r.id));
  emit refreshed();
  w->copyQueue.start([this,parent = QPointer<QWidget>(parent),r,title,asset,epoch = w->generation,
                       owner = w->owner,token = cancel.get_token()]() mutable {
    am::repository::Json preview;
    am::contracts::JobSpec spec;
    QString error, job;
    auto result = owner->write([&](am::catalog::Catalog& catalog) -> am::Result<void> {
      if (r.confirmed) {
        auto ready = cp::prepare(options,catalog,r,token);
        if (!ready) return ready.error();
        spec = std::move(*ready);
      } else {
        auto estimate = cp::preview(options,catalog,r,token);
        if (!estimate) return estimate.error();
        preview = std::move(*estimate);
      }
      return {};
    });
    if (!result) error = message(result.error());
    else if (r.confirmed && !token.stop_requested()) {
      auto ticket = owner->enqueue(spec);
      if (ticket) job = q(ticket->id);
      else error = message(ticket.error());
    }
    QMetaObject::invokeMethod(this,[this,parent,r,title,asset,epoch,token,job,error,preview = std::move(preview)]() mutable {
      if (token.stop_requested()) return;
      busy.remove(q(r.id));
      if (!current(epoch)) return;
      if (!job.isEmpty()) {
        w->fileActions->submitted.insert(job,asset);
        w->fileActions->refresh();
      }
      if (!error.isEmpty()) w->warn(error);
      if (r.confirmed || !error.isEmpty()) {
        scan();
        return;
      }
      emit refreshed();
      if (!parent) return;
      const bool replace = r.action == cp::Action::replace;
      const auto& input = preview.at("files").front();
      if (input.at("status") == "unchanged") return w->warn(tr("The file is unchanged."));
      const bool duplicate = input.at("status") == "skipped_duplicate";
      const auto caption = replace ? tr("Replace in Asset") : tr("Add as New File");
      const auto question = (replace ? tr("Replace “%1” in “%2”?") : tr("Add “%1” to “%2”?")).arg(q(r.relative),title);
      QStringList notes{tr("Make sure the other application has finished saving.")};
      notes << (replace ? tr("The previous version will not be kept. This cannot be undone.") :
                          tr("The original file will remain in the asset."));
      if (duplicate) notes << tr("This content is already in the asset.");
      notes << tr("SHA-256: %1").arg(q(r.sha256));
      auto* dialog = FileActions::confirmation(parent,caption,question,notes,replace ? tr("Replace") : tr("Add"),duplicate,!replace);

      connect(dialog,&QDialog::finished,this,[this,parent,r,title,asset,epoch,duplicate](int answer) mutable {
        if (!current(epoch) || !answer || !parent) return;
        if (duplicate && answer == 1) {
          w->warn(tr("Not added. This content is already in the asset. Use Discard Changes to remove the working file."));
          return;
        }
        r.keep_duplicates = duplicate && answer == 2;
        r.confirmed = true;
        submit(parent,r,title,asset);
      });
      dialog->open();
    });
  });
}
