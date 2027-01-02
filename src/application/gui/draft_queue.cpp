#include "window_rules.hpp"
#include "translations.hpp"
#include "source_input.hpp"
#include "draft_queue.hpp"
#include "am/foundation/tag_key.hpp"
#include "file_actions.hpp"
#include "job_center.hpp"
#include "am/application/asset_service.hpp"
#include "am/application/metadata_service.hpp"
#include "am/application/window_owner.hpp"
#include "catalog.hpp"
#include "search.hpp"
#include "inspector.hpp"
#include "window.hpp"
#include <QAction>
#include <QEventLoop>
#include <QLabel>
#include <QMessageBox>
#include <QProgressDialog>
#include <QPushButton>
#include <QStatusBar>
#include <QToolButton>

namespace {
using Json = nlohmann::json;
using am::metadata::Request;
QString message(const am::Error& e) {
  return guiMessage(e);
}
QString assetId(const Json& data) {
  return QString::fromStdString(data.at("asset").at("id").get<std::string>());
}
QString describe(const Request& r, const DraftQueue::Name& original = {}, const Json* fields = nullptr, const am::metadata::Json* base = nullptr) {
  auto text = [&](const char* name) {
    const auto& v = r.args.at(name);
    return QString::fromStdString(v.is_string() ? v.get<std::string>() : v.dump());
  };
  auto fileName = [&](const QString& id) {
    const auto name = original ? original(id) : QString{};
    return name.isEmpty() ? DraftQueue::tr("Linked file") : name;
  };
  auto customName = [&](const QString& id) {
    if (fields)
      for (const auto& def : *fields)
        if (def.at("id") == id.toStdString()) return QString::fromStdString(def.value("name", ""));
    return DraftQueue::tr("Custom field");
  };
  if (r.group == "source") {
    Json row;
    if (base && base->contains("origin") && base->at("origin").contains("sources"))
      for (const auto& item : base->at("origin").at("sources"))
        if (item.at("id") == r.args.at("source_id")) row = item;
    if (row.is_null()) row = Json::object();
    row.update(Json(r.args));
    const auto title = sourceText(row);
    if (r.action == "add") return DraftQueue::tr("Add source · %1").arg(title);
    if (r.action == "remove") return DraftQueue::tr("Remove source · %1").arg(title);
    if (r.action == "confirm") return DraftQueue::tr("Confirm source · %1").arg(title);
    return DraftQueue::tr("Edit source · %1").arg(title);
  }
  if (r.group == "suggestion") {
    const auto& s = r.args.at("snapshot");
    const auto target = Json::parse(s.at("target_json").get<std::string>());
    const auto name = target.contains("field_id")
                          ? customName(QString::fromStdString(target.value("field_id", "")))
                          : QString::fromStdString(target.value("field", ""));
    return (r.action == "confirm" ? DraftQueue::tr("Confirm %1 · %2") : DraftQueue::tr("Record rejection · %1 · %2"))
        .arg(name, QString::fromStdString(s.at("value_json").get<std::string>()));
  }
  if (r.group == "cover") {
    auto name = original ? original(text("value")) : QString();
    return DraftQueue::tr("Cover · %1").arg(name.isEmpty() ? QStringLiteral("—") : name);
  }
  auto field = [&] {
    auto id = text("field");
    return r.group == "field" ? customName(id) : id;
  };
  if (r.action == "clear") return DraftQueue::tr("Clear %1").arg(field());
  auto value = text("value");
  if (r.action == "set") {
    if (r.group == "meta" && r.args.value("field", "") == "authors" && r.args.at("value").is_array()) {
      QStringList authors;
      for (const auto& author : r.args.at("value")) {
        auto name = QString::fromStdString(author.value("name", ""));
        if (author.contains("role")) name += " · " + QString::fromStdString(author.value("role", ""));
        authors << name;
      }
      value = authors.join(", ");
    }
    if (r.group == "meta" && r.args.value("field", "") == "license" && r.args.at("value").is_object()) {
      QStringList parts;
      for (const auto& [key, item] : r.args.at("value").items()) {
        if (!item.is_string()) continue;
        const auto entry = QString::fromStdString(item.get<std::string>());
        parts << (key == "file_ref" ? fileName(entry) : entry);
      }
      value = parts.join(" · ");
    }
    if (r.group == "field" && fields)
      for (const auto& def : *fields)
        if (def.at("id") == r.args.at("field") && def.value("type", "") == "file_ref") {
          value = fileName(value);
          break;
        }
    if (r.args.contains("unit")) value += " " + text("unit");
    return DraftQueue::tr("Set %1 to %2").arg(field(), value);
  }
  const auto noun = r.group == "tag" ? DraftQueue::tr("tag") : DraftQueue::tr("category");
  if (r.action == "add") return DraftQueue::tr("Add %1 · %2").arg(noun, value);
  if (r.action == "remove") return DraftQueue::tr("Remove %1 · %2").arg(noun, value);
  if (r.args.contains("to")) return DraftQueue::tr("Replace %1 with %2").arg(value, text("to"));
  return DraftQueue::tr("Replace list · %1").arg(value);
}
}  // namespace

DraftQueue::DraftQueue(MainWindow* w) : QObject(w), window(w) {
  storage.setMaxThreadCount(1);
  hints.setMaxThreadCount(1);
  worker.setMaxThreadCount(1);
  worker.setExpiryTimeout(-1);
}
DraftQueue::~DraftQueue() {
  hintStop.request_stop();
  hints.waitForDone();
  storage.waitForDone();
  worker.waitForDone();
}

void DraftQueue::bind() {
  status = new QLabel;
  status->setObjectName("draftStatus");
  status->setTextFormat(Qt::PlainText);
  window->statusBar()->addPermanentWidget(status);
  for (const auto* id : {"edit.write", "edit.discard"}) {
    auto* button = new QToolButton;
    button->setDefaultAction(window->actions.at(id));
    button->setToolButtonStyle(Qt::ToolButtonTextOnly);
    window->statusBar()->addPermanentWidget(button);
    buttons << button;
    button->hide();
  }
  status->hide();
}

void DraftQueue::reset() {
  hintStop.request_stop();
  sources.clear();
  emit sourcesReady();
  loaded = false;
  selected.clear();
  entries.clear();
  projectedKeys.clear();
  order.clear();
  tags.clear();
  choices = {};
  definitions = Json::array();
  update();
}

void DraftQueue::open() {
  reset();
  window->catalog->model->draftState = PictureState::pending;
  const auto library = window->libraryId.toStdString();
  const auto root = window->libraryPath.toStdU16String();
  const auto epoch = window->generation;
  storage.start([this, epoch, library, root, directory = window->config.location.directory] {
    auto drafts = app::DraftStore(directory, library).load();
    QMetaObject::invokeMethod(this, [this, epoch, drafts = std::move(drafts)] {
      if (window->closed || window->generation != epoch) return;
      auto* model = window->catalog->model;
      if (!drafts) {
        model->draftState = PictureState::unavailable;
        if (model->filteringPictures()) emit model->picturesChanged();
        window->warn(tr("Cannot open saved drafts. Editing is disabled.") + " " + message(drafts.error()), drafts.error().message_id);
        return;
      }
      loaded = true;
      for (const auto& draft : *drafts) {
        const auto id = QString::fromStdString(draft.batch.id);
        entries[id].draft = draft;
        order.append(id);
        update(id);
      }
      model->draftState = PictureState::clear;
      if (model->filteringPictures()) emit model->picturesChanged();
      update();
      if (!entries.empty() && editable()) prompt(true);
    });
  });
  reloadValues();
}
void DraftQueue::reloadSources() {
  hintStop.request_stop();
  hintStop = {};
  const auto library = window->libraryId.toStdString();
  if (library.empty()) return;
  hints.start([this, token = hintStop.get_token(), library, root = window->libraryPath.toStdU16String(),
               before = beforeSourceRead] {
    if (token.stop_requested()) return;
    if (before) before(token);
    auto reader = am::catalog::query::Service::open(root);
    if (!reader || token.stop_requested()) return;
    auto info = reader->info({token, {}});
    if (!info || info->at("library_id") != library) return;
    auto all = reader->all_source_hints({token, {}});
    if (!all || token.stop_requested()) return;
    QMetaObject::invokeMethod(this, [this, token, rows = std::move(all->rows)]() mutable {
      if (token.stop_requested() || window->closed) return;
      sources = std::move(rows);
      emit sourcesReady();
    });
  });
}

void DraftQueue::reloadValues() {
  reloadSources();
  const auto library = window->libraryId.toStdString();
  if (library.empty()) return;
  storage.start([this, epoch = window->generation, library, root = window->libraryPath.toStdU16String()] {
    auto session = am::catalog::query::Service::open(root);
    if (!session) return;
    auto info = session->info();
    if (!info || info->at("library_id") != library) return;
    auto values = session->editor_values();
    auto fields = app::edit_metadata(root, {"field", "list", {}, Json::object(), {}, {}}, nullptr, library);
    QMetaObject::invokeMethod(this, [this, epoch, values = std::move(values), fields = std::move(fields)]() mutable {
      if (window->generation != epoch || window->closed) return;
      if (values) {
        choices = std::move(*values);
        tags.clear();
        for (const auto& t : choices.tags) tags << QString::fromStdString(t.display);
      }
      if (fields) definitions = Json(fields->at("items"));
      emit changed({});
    });
  });
}

bool DraftQueue::editable() const {
  return loaded && window->hasLibrary() && !window->options.safe && window->config.writable;
}
bool DraftQueue::canWrite() const {
  if (!editable()) return false;
  if (window->catalog->inspector && window->catalog->inspector->hasInput()) return true;
  for (const auto& id : order)
    if (active != id && !queue.contains(id) && entries.constFind(id)->problem.isEmpty()) return true;
  return false;
}
bool DraftQueue::canDiscard() const {
  return editable() && !entries.empty() && active.isEmpty() && queue.empty();
}

void DraftQueue::update(const QString& id) {
  if (!id.isEmpty()) {
    auto i = entries.constFind(id);
    auto state = i == entries.cend() ? AssetRow::Clean :
                 queue.contains(id) && bulkPending(id.toStdString()) ? AssetRow::Waiting :
                 active == id || queue.contains(id) ? AssetRow::Writing :
                 i->problem.isEmpty() ? AssetRow::Dirty : AssetRow::Failed;
    projectedKeys.remove(id);
    window->catalog->model->setEdit(id, state);
  }
  auto text = tr("%1 unsaved").arg(entries.size());
  if (pending && !writing) text += tr(" · Saving draft…");
  if (waiting) text += tr(" · Waiting for the library…");
  else if (!active.isEmpty()) text += tr(" · Writing %1 of %2…").arg(done + 1).arg(done + 1 + queue.size());
  if (entries.empty()) status->clear();
  else if (writing && done && !waiting) status->setText(text);  // Only the start of a batch enters the history.
  else window->setStatus(status, text);
  AM_LOG(debug, "gui", "draft.queue", "Draft queue updated",
         {{"asset_id", id.toStdString()}, {"active", active.toStdString()}, {"queued", std::int64_t(queue.size())},
          {"pending", std::int64_t(pending)}, {"waiting", waiting}, {"writing", writing}});
  status->setVisible(!entries.empty());
  for (auto* button : buttons) button->setVisible(!entries.empty());
  window->refresh();
  emit changed(id);
  emit progress();
}

void DraftQueue::rememberSourceKind(const std::string& kind) {
  if (window->config.data.last_source_kind == kind ||
      std::find(app::source_kinds.begin(), app::source_kinds.end(), kind) == app::source_kinds.end()) return;
  window->config.data.last_source_kind = kind;
  window->save(File::ui);
}

QString DraftQueue::add(const Json& details, Request action) {
  return addTogether(details, {std::move(action)});
}

QString DraftQueue::addTogether(const Json& details, std::vector<Request> actions) {
  if (!editable() || details.empty() || details.value("library_id", window->libraryId.toStdString()) != window->libraryId.toStdString() ||
      details.value("in_trash", false)) return tr("Editing is unavailable.");
  const auto id = assetId(details);
  // Validate the entire gesture before publishing either side of a move.
  auto draft = entries.value(id).draft;
  if (draft.batch.actions.empty()) {
    draft.batch = {id.toStdString(), details.at("revision").get<std::uint64_t>(), details.at("manifest_sha256").get<std::string>(), {}};
    draft.base["metadata"] = details.at("asset").value("metadata", Json::object());
    if (details.contains("primary_preview")) draft.base["primary_preview"] = details.at("primary_preview");
  }
  std::string preferred;
  bool undo = false;
  for (auto& action : actions) {
    action.id = id.toStdString();
    if (action.group == "tag" && (action.action != "replace" || action.args.contains("to")))
      action.args["by_key"] = true;
    if (action.group == "source") {
      if (!draft.base.contains("origin")) draft.base["origin"] = details.value("origin", Json::object());
      if (action.action == "add") preferred = action.args.value("kind", "");
      // A new row may have been edited across changes to other sources.
      // Its removal cancels every unsent action for the row, just like Undo.
      auto& list = draft.batch.actions;
      const auto start = list.begin() + static_cast<std::ptrdiff_t>(draft.submitted);
      auto same = [&](const auto& r) {
        return r.group == "source" && r.args.at("source_id") == action.args.at("source_id");
      };
      const bool cancelAdd = action.action == "remove" && std::any_of(start, list.end(), [&](const auto& r) {
        return r.action == "add" && same(r);
      });
      if (action.action == "undo" || cancelAdd) {
        auto end = std::remove_if(start, list.end(), same);
        if (end == list.end()) return tr("This change is already being written.");
        list.erase(end, list.end());
        auto check = app::projected(draft);
        if (!check) return message(check.error());
        undo = undo || !cancelAdd;
        continue;
      }
    }
    auto folded = app::fold(draft, action, draft.submitted);
    if (!folded) return message(folded.error());
    draft = std::move(*folded);
  }
  rememberSourceKind(preferred);
  if (draft.batch.actions.empty() && !entries.contains(id)) return {};
  if (!entries.contains(id)) order.append(id);
  auto& entry = entries[id];
  entry.draft = std::move(draft);
  if (entry.draft.batch.actions.empty()) discard(id);
  else {
    if (undo) { entry.problem.clear(); entry.current = {}; }
    entry.outcomes.clear();
    save(id);
    update(id);
  }
  return {};
}

const TagKeys& DraftQueue::projectedTags(const QString& id) {
  const auto cached = projectedKeys.constFind(id);
  if (cached != projectedKeys.cend()) return cached.value();
  auto& result = projectedKeys[id];
  const auto it = entries.constFind(id);
  if (it == entries.cend()) return result;
  const auto projected = app::projected(it->draft);
  if (projected && projected->contains("metadata")) {
    for (const auto& tag : projected->at("metadata").value("tags", Json::array())) {
      auto key = am::unicode::tag_search_key(tag.get_ref<const std::string&>());
      if (key) result.insert(std::move(*key));
    }
  }
  return result;
}

Json DraftQueue::overlay(const Json& data) const {
  if (!data.is_object() || data.value("library_id", window->libraryId.toStdString()) != window->libraryId.toStdString())
    return data;
  auto i = entries.constFind(assetId(data));
  if (i == entries.cend()) return data;
  auto projection = app::projected(i->draft);
  if (!projection) return data;
  auto result = data;
  result["asset"]["metadata"] = projection->at("metadata");
  if (projection->contains("origin")) result["origin"] = projection->at("origin");
  if (std::ranges::any_of(i->draft.batch.actions, [](const auto& a) { return a.group == "cover"; }))
    result["primary_preview"] = projection->value("primary_preview", Json(nullptr));
  for (const auto& def : definitions) {
    auto& list = result["field_definitions"];
    if (std::none_of(list.begin(), list.end(), [&](const auto& item) { return item.at("id") == def.at("id"); }))
      list.push_back(def);
  }
  return result;
}

QString DraftQueue::summary(const QString& id, const Name& original) const {
  const auto i = entries.constFind(id);
  if (i == entries.cend()) return {};
  QStringList lines;
  if (!i->problem.isEmpty()) {
    lines << tr("Write incomplete. The draft was kept.") << i->problem;
    if (i->current.batch.revision) {
      lines << tr("Base revision %1 · Current revision %2").arg(i->draft.batch.revision).arg(i->current.batch.revision);
      const auto diff = Json::diff(Json(i->draft.base), Json(i->current.base));
      bool claims = false, origin = false;
      for (const auto& item : diff) {
        auto path = QString::fromStdString(item.at("path").get<std::string>());
        if (path.startsWith("/origin")) {
          if (!origin && i->current.base.contains("origin") && i->draft.base.contains("origin"))
            lines << tr("The sources for this asset changed.");
          origin = true;
          continue;
        }
        if (path.startsWith("/metadata/claims")) {
          if (!claims) lines << tr("The claims for this asset changed.");
          claims = true;
          continue;
        }
        if (path.startsWith("/metadata/")) path.remove(0, 10);
        if (path.contains("primary_preview") || path.contains("custom_values") || path.contains("license")) {
          lines << tr("A file reference or field value changed.");
          continue;
        }
        if (item.contains("value")) lines << tr("%1 now %2").arg(path, QString::fromStdString(item.at("value").dump()));
        else lines << tr("%1 removed").arg(path);
      }
    }
  } else if (active == id || queue.contains(id)) {
    lines << (bulkPending(id.toStdString()) ? tr("Waiting for bulk edit") :
              waiting ? tr("Waiting for the library…") : tr("Writing changes…"));
  } else lines << tr("Changed, not written");
  for (size_t n = 0; n < i->draft.batch.actions.size(); ++n) {
    if (n && n == i->draft.submitted) lines << tr("Next write");
    auto line = describe(i->draft.batch.actions[n], original, &definitions, &i->draft.base);
    if (n < i->outcomes.size() && i->outcomes[n].state == "needs_decision" &&
        i->outcomes[n].message_id != "am.metadata.source_referenced")
      line += tr(" · Supporting claim requires a decision");
    lines << line;
  }
  return lines.join('\n');
}

void DraftQueue::save(const QString& id) {
  ++pending;
  const auto store = app::DraftStore(window->config.location.directory, window->libraryId.toStdString());
  storage.start([this, store, id, draft = entries[id].draft] {
    QElapsedTimer elapsed;
    elapsed.start();
    auto result = store.save(draft);
    AM_LOG(info, "gui", "draft.save", "Local draft save finished",
           {{"asset_id", id.toStdString()}, {"success", bool(result)}, {"duration_ms", std::int64_t(elapsed.elapsed())}},
           result ? nullptr : &result.error());
    QMetaObject::invokeMethod(this, [this, id, result = std::move(result)] {
      --pending;
      if (!result) {
        auto problem = tr("Could not save the draft.") + " " + message(result.error());
        window->warn(problem, result.error().message_id);
        if (entries.contains(id)) entries[id].problem = problem;
        queue.removeAll(id);
        update(id);
      }
      pump();
      if (pending == 0 && !writing && !entries.empty()) window->setStatus(status, tr("%1 unsaved").arg(entries.size()));
      emit progress();
    });
  });
}

void DraftQueue::select(const QString& id) {
  if (id != selected) leave(std::exchange(selected, id));
}
void DraftQueue::leave(const QString& id) {
  if (editable() && !closing && window->config.data.write_changes == "on_leave") enqueue(id);
}
void DraftQueue::enqueue(const QString& id) {
  auto it = entries.constFind(id);
  if (it == entries.cend() || !it->problem.isEmpty() || active == id || queue.contains(id)) return;
  queue.append(id);
  update(id);
  pump();
}
void DraftQueue::writeAll() {
  if (!editable() || !window->catalog->inspector->flushInputs()) return;
  const auto ids = order;
  for (const auto& id : ids) {
    if (!entries.contains(id) || !entries[id].problem.isEmpty()) continue;
    enqueue(id);
  }
}

bool DraftQueue::bulkPending(const std::string& id) const {
  return targets.waiting(id) || (window->owner && window->owner->bulk_pending(id));
}

void DraftQueue::setBulk(bool running, app::BulkTargets next) {
  if (running) targets = std::move(next);
  else {
    for (auto& entry : entries)
      if (entry.problem.isEmpty()) targets.follow(entry.draft.batch);
    targets = {};
  }
  const auto ids = queue;
  for (const auto& id : ids) update(id);
  pump();
}

void DraftQueue::completed(const std::string& asset, std::optional<std::uint64_t> revision) {
  targets.completed(asset, revision);
  if (bulkPending(asset)) return;
  const auto id = QString::fromStdString(asset);
  if (queue.contains(id)) update(id);
  pump();
}

bool DraftQueue::reviewing(const QString& id) const {
  const auto i = entries.constFind(id);
  return active == id || (i != entries.cend() && i->draft.submitted) || std::any_of(dismissals.begin(), dismissals.end(),
      [&](const auto& r) { return r.id == id.toStdString(); });
}

QString DraftQueue::decision(const QString& id, const Json& snapshot) const {
  auto i = entries.constFind(id);
  if (i != entries.cend())
    for (const auto& r : i->draft.batch.actions)
      if (r.group == "suggestion" && Json(r.args.at("snapshot")) == snapshot)
        return r.action == "confirm" ? tr("Confirmed · Changed, not written") : tr("Rejection · Changed, not written");
  return {};
}

void DraftQueue::review(const Json& details, const Json& items, const std::string& action) {
  if (!editable() || details.empty() || details.value("library_id", window->libraryId.toStdString()) != window->libraryId.toStdString() ||
      details.value("in_trash", false) || items.empty()) return;
  const auto id = assetId(details);
  if (reviewing(id)) return;
  if (action != "dismiss") {
    for (const auto& s : items) {
      if (!s.value("problem", "").empty()) continue;
      auto error = add(details, {"suggestion", action, {}, {{"snapshot", s.at("snapshot")}}, {}, {}});
      if (!error.isEmpty()) { window->warn(error); break; }
    }
    return;
  }
  Request request{"suggestion", "dismiss", id.toStdString(), {}, {}, {}};
  // An explicit copy: GCC finds push_back(const value_type&) ambiguous here.
  for (const auto& s : items) request.args["snapshots"].emplace_back(Json(s.at("snapshot")));
  dismissals.append(std::move(request));
  update(id);
  pump();
}

void DraftQueue::dismissNext() {
  dismissing = true;
  writing = true;
  worker.start([this, owner = window->owner, request = dismissals.front()] {
    owner->drafts_pending(true);
    auto r = app::edit_metadata(*owner, request);
    QMetaObject::invokeMethod(this, [this, r = std::move(r)] {
      const auto finished = dismissals.takeFirst();
      auto id = QString::fromStdString(finished.id);
      if (!r) window->warn(message(r.error()), r.error().message_id);
      else {
        if (entries.contains(id)) {
          auto& e = entries[id];
          for (const auto& snapshot : finished.args.at("snapshots")) {
            auto folded = app::fold(e.draft, {"suggestion", "dismiss", finished.id, {{"snapshot", snapshot}}, {}, {}});
            if (folded) e.draft = std::move(*folded);
          }
          if (e.draft.batch.actions.empty()) discard(id);
          else { e.outcomes.clear(); save(id); }
        }
        reloadValues();
        window->catalog->reload();
        window->catalog->searchBar->refreshIndex();
      }
      dismissing = false;
      update(id);
      pump();
    });
  });
}

void DraftQueue::pump() {
  if (dismissing || !active.isEmpty() || releasing) return;
  // Keep dismissal priority, but only among assets ready to write.
  auto dismiss = std::find_if(dismissals.cbegin(), dismissals.cend(), [&](const auto& request) {
    return !bulkPending(request.id);
  });
  if (dismiss != dismissals.cend()) {
    dismissals.move(dismiss - dismissals.cbegin(), 0);
    dismissNext();
    return;
  }
  auto next = std::find_if(queue.cbegin(), queue.cend(), [&](const QString& id) {
    return !bulkPending(id.toStdString());
  });
  if (next == queue.cend()) {
    if (writing) {
      releasing = true;
      worker.start([this, owner = window->owner] {
        owner->drafts_pending(false);
        QMetaObject::invokeMethod(this, [this] {
          releasing = writing = false;
          done = 0;
          window->catalog->model->checkIndex();
          pump();
          emit progress();
        });
      });
    }
    return;
  }
  // The database worker must have acknowledged the draft before its ZIP write.
  if (pending) return;
  active = queue.takeAt(next - queue.cbegin());
  writeTime.start();
  auto& draft = entries[active].draft;
  if (!draft.submitted) draft.submitted = draft.batch.actions.size();
  writing = true;
  submit();
}

void DraftQueue::submit() {
  auto batch = entries[active].draft.batch;
  batch.actions.resize(entries[active].draft.submitted);
  window->owner->follow_bulk(batch);
  targets.follow(batch);
  worker.start([this, owner = window->owner, batch = std::move(batch)] {
    owner->drafts_pending(true);
    app::EditDraft current;
    std::vector<am::metadata::Outcome> outcomes;
    auto r = app::write_draft(*owner, batch, outcomes, current);
    QMetaObject::invokeMethod(this, [this, r = std::move(r), current = std::move(current),
                                     outcomes = std::move(outcomes)]() mutable {
      complete(std::move(r), std::move(current), std::move(outcomes));
    });
  });
  if (!waiting) update(active);
}

void DraftQueue::complete(am::Result<void> r, app::EditDraft current, std::vector<am::metadata::Outcome> outcomes) {
  if (!r && r.error().message_id == "am.library.locked") {
    if (!waiting) { waiting = true; update(active); }
    QTimer::singleShot(300, this, &DraftQueue::submit);  // Retry interval hypothesis.
    return;
  }
  waiting = false;
  auto id = std::exchange(active, {});
  AM_LOG(info, "gui", "draft.write", "Draft write finished",
         {{"asset_id", id.toStdString()}, {"zip_bytes", current.base.is_object() ? current.base.value("zip_bytes", std::uint64_t{}) : std::uint64_t{}},
          {"success", bool(r)}, {"duration_ms", std::int64_t(writeTime.elapsed())}},
         r ? nullptr : &r.error());
  // The observed size belongs to diagnostics, not to a draft's conflict diff.
  if (current.base.is_object()) current.base.erase("zip_bytes");
  auto& e = entries[id];
  const auto count = std::exchange(e.draft.submitted, current.submitted);
  ++done;
  if (!r) {
    if (e.draft.submitted) save(id);
    e.problem = message(r.error());
    if (r.error().message_id == "am.files.draft_reference")
      e.problem = FileActions::failure(r.error().message_id, r.error().ctx.detail,
                                       Json{{"field_definitions", definitions}});
    window->recordMessage(e.problem, am::log::Level::error, r.error().message_id);
    e.current = std::move(current);
    e.outcomes = std::move(outcomes);
  } else {
    auto& actions = e.draft.batch.actions;
    const auto end = actions.begin() + static_cast<std::ptrdiff_t>(count);
    const bool reviewed = std::any_of(actions.begin(), end, [](const auto& a) { return a.group == "suggestion"; });
    reloadValues();
    // write_draft only returns origin for a submitted source action. A later
    // source edit may already be waiting behind the submitted metadata prefix.
    if (!current.base.contains("origin") && e.draft.base.contains("origin") &&
        std::any_of(end, actions.end(), [](const auto& r) { return r.group == "source"; }))
      current.base["origin"] = e.draft.base.at("origin");
    emit committed(id, current);
    current.batch.actions.assign(end, actions.end());
    e.draft = std::move(current);
    save(id);
    if (e.draft.batch.actions.empty()) {
      entries.remove(id);
      order.removeAll(id);
    } else queue.append(id);
    if (reviewed) {
      window->catalog->reload();
      window->catalog->searchBar->refreshIndex();
    }
  }
  update(id);
  pump();
}

void DraftQueue::retry(const QString& id) {
  if (!editable() || !entries.contains(id) || active == id) return;
  auto& e = entries[id];
  auto d = e.draft;
  for (size_t i = 0; i < e.outcomes.size() && i < d.batch.actions.size(); ++i) {
    if (e.outcomes[i].state != "needs_decision" || e.outcomes[i].message_id == "am.metadata.source_referenced") continue;
    auto name = id;
    if (d.base.contains("metadata")) {
      const auto& metadata = d.base.at("metadata");
      if (metadata.contains("title") && metadata.at("title").is_string())
        name = QString::fromStdString(metadata.at("title").get<std::string>());
    }
    rules::Question box(window, "draftDecision", tr("Supporting Claim"),
        tr("Replace the value in “%1”?").arg(name.isEmpty() ? id : name),
        {describe(d.batch.actions[i]), tr("The supporting claim will be removed.")}, tr("Replace"));
    if (!box.exec()) return;
    d.batch.actions[i].drop_supporting_claims = true;
  }
  if (e.current.batch.revision) {
    d.batch.revision = e.current.batch.revision;
    d.batch.manifest_sha256 = e.current.batch.manifest_sha256;
    d.base = e.current.base;
  }
  e = Entry{};
  e.draft = std::move(d);
  save(id);
  enqueue(id);
}

void DraftQueue::discard(const QString& id) {
  if (!editable() || active == id || !entries.contains(id)) return;
  queue.removeAll(id);
  entries[id].draft.batch.actions.clear();
  save(id);
  entries.remove(id);
  order.removeAll(id);
  update(id);
}

void DraftQueue::discardAll() {
  if (!canDiscard()) return;
  const auto ids = order;
  for (const auto& id : ids) discard(id);
}

bool DraftQueue::prompt(bool reopening) {
  rules::Question box(window, "draftDecision", tr("Unsaved Changes"),
      reopening ? tr("Write recovered drafts to these assets?") : tr("Write changes to these assets?"),
      {}, tr("Write"), tr("Cancel"), rules::Question::Cancel, tr("Discard"));
  // Drafts already hold the original title. Refresh from the catalog as a
  // single list while the question is open, including off-screen assets.
  box.setToolTip(order.join('\n'));
  auto populate = [keys = order, guard = QPointer<rules::Question>(&box)](const AssetNames& names) {
    if (!guard) return;
    QStringList titles;
    for (const auto& id : keys) titles << tr("“%1”").arg(names.display(id));
    guard->setNotes(titles << tr("Write saves the changes to the assets. Discard removes the drafts."));
  };
  AssetNames saved;
  for (const auto& id : order) {
    const auto& base = entries[id].draft.base;
    if (!base.contains("metadata")) continue;
    const auto& metadata = base.at("metadata");
    if (!metadata.contains("title") || !metadata.at("title").is_string()) continue;
    const auto title = QString::fromStdString(metadata.at("title").get<std::string>());
    if (!title.trimmed().isEmpty() && title != id) saved.labels[id] = title;
  }
  populate(saved);
  storage.start([this, root = window->libraryPath.toStdU16String(), library = window->libraryId.toStdString(),
                 ids = QSet<QString>(order.cbegin(), order.cend()), populate] {
    auto names = readAssetNames(root, library, ids);
    QMetaObject::invokeMethod(this, [populate, names = std::move(names)] { populate(names); });
  });
  const auto answer = box.exec();
  if (answer == 1) writeAll();
  else if (answer == 2) discardAll();
  else return false;
  return true;
}

bool DraftQueue::finish() {
  if (closing || !window->catalog->inspector->flushInputs()) return false;
  if (!hasChanges() && !writing) return true;
  if (!editable()) return true;
  closing = true;
  auto wait = [this] {
    if (drained()) return;
    QProgressDialog dialog(tr("Writing changes…"), {}, 0, 0, window);
    dialog.setCancelButton(nullptr);
    dialog.setWindowModality(Qt::ApplicationModal);
    dialog.setWindowTitle(tr("Unsaved Changes"));
    QEventLoop loop;
    connect(this, &DraftQueue::progress, &loop, [&] {
      dialog.setLabelText(status->text());
      if (drained()) loop.quit();
    });
    dialog.show();
    loop.exec();
  };
  wait();
  const bool accepted = entries.empty() || prompt(false);
  if (accepted) wait();
  closing = false;
  return accepted && entries.empty();
}
