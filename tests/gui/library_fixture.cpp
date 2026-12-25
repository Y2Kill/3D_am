#include "am/application/metadata_service.hpp"
#include "am/storage/db/sqlite.hpp"
#include "am/application/job_service.hpp"
#include <iostream>
#include "am/foundation/uuid.hpp"
#include <QCoreApplication>

// Test-process entry points. Only these synthetic libraries bypass production
// volume classification so the same writer tests run on Linux.
int libraryFixture(const QString& mode, const QString& path, const QString& asset) {
  am::library::OpenOptions options;
  options.capabilities.emplace();
  options.capabilities->mode = am::repository::StorageMode::full;
  options.capabilities->filesystem = "synthetic test volume";
  if (mode == "--raw-owner") {
    // Lock without opening Catalog, which would refresh the projection.
    auto lib = am::library::Library::open(path.toStdU16String(), options);
    if (!lib) return 1;
    std::cout << "locked" << std::endl;
    std::cin.get();
    return 0;
  }
  auto service = am::application::JobService::open(path.toStdU16String(), {}, options);
  if (!service) return 1;
  if (mode == "--trash-fixture") {
    auto& catalog = service->catalog();
    const auto moved = catalog.trash({catalog.library().config().library_id, asset.toStdString()});
    return moved && moved->warnings.empty() ? 0 : 4;
  }
  if (mode == "--owner") {
    std::cout << "locked" << std::endl;
    std::cin.get();
    return 0;
  }
  am::contracts::JobSpec probe;
  probe.type = "dev.probe";
  probe.params_json = R"({"ask":true,"steps":1})";
  if (!service->enqueue(probe)) return 2;
  return service->run() ? 0 : 3;
}

bool supportTitle(const QString& path, const QString& id) {
  am::library::OpenOptions opening;
  opening.capabilities.emplace();
  opening.capabilities->mode = am::repository::StorageMode::full;
  auto catalog = am::catalog::Catalog::open(path.toStdU16String(), opening);
  if (!catalog) return false;
  am::repository::ChangeRequest change;
  change.ref = {catalog->library().config().library_id, id.toStdString()};
  auto snap = catalog->library().assets().snapshot(change.ref);
  if (!snap) return false;
  change.expected_rev = snap->revision();
  change.ops.emplace_back(am::repository::AddClaim{am::metadata::Json{
      {"id", am::Uuid::v4().to_string()}, {"target", {{"kind", "standard"}, {"field", "title"}}},
      {"relation", "supports_selected"}, {"method", "user_input"}, {"created_at", "2026-12-21T00:00:00Z"}}});
  return bool(catalog->change(change));
}

bool storageWritable(const QString& path) {
  auto lib = am::library::Library::open(path.toStdU16String());
  return lib || lib.error().message_id != "am.library.storage_read_only";
}
bool setFixtureIndex(const QString& path, const char* sql) {
  auto db = am::db::Connection::open((path + "/.am/index.sqlite").toStdU16String());
  return db && db->exec(sql);
}
bool savedSearchFixture(const QString& path) {
  auto db = am::db::Connection::open((path + "/.am/userdata.sqlite").toStdU16String());
  return db && db->exec(R"(INSERT INTO saved_searches(search_id,name,query_json,created_at,updated_at) VALUES
    ('s1','Old','{"v":1,"where":{"field":"health","op":"eq","value":"ok"}}','2026','2026'),
    ('s2','Pending','{"v":2,"where":{"field":"review","op":"eq","value":"pending"}}','2026','2026'),
    ('s3','Future','{"v":3,"where":null}','2026','2026'),
    ('s4','Broken','{','2026','2026'))");
}
bool outdateFormats(const QString& path) {
  auto lib = am::library::Library::open(path.toStdU16String());
  if (!lib) return false;
  auto db = am::db::Connection::borrow(lib->database(am::library::DatabaseKind::index));
  return bool(
      db.exec("UPDATE meta SET value='0' WHERE key='file_types_version'; "
              "UPDATE assets SET formats='[]'; DELETE FROM asset_formats;"));
}
QString makeCollection(const QString& path, const QString& asset) {
  am::metadata::Request req;
  req.group = "collection";
  req.action = "add-assets";
  req.id = "favorites";
  req.args["assets"] = am::metadata::Json::array({asset.toStdString()});
  auto r = am::application::edit_metadata(path.toStdU16String(), req);
  return r ? QString::fromStdString(r->at("object").at("id").get<std::string>()) : QString();
}

bool rejectsWrongLibrary(const QString& path) {
  am::metadata::Request req;
  req.group = "saved-search";
  req.action = "add";
  req.args["name"] = "Wrong library";
  req.args["value"] = {{"v", 1}, {"where", nullptr}};
  const auto root = path.toStdU16String();
  auto save = am::application::edit_metadata(root, req, nullptr, "unexpected");
  auto formats = am::application::update_library_formats(root, "unexpected");
  return !save && !formats && save.error().message_id == "am.library.config_invalid" &&
         formats.error().message_id == "am.library.config_invalid";
}

#include "../performance/gen_library/plan.hpp"

bool viewerFixture(const QString& path, const QString& fixtures, bool interleave, bool proposals, bool large, bool editor, bool extended) {
  using namespace am;
  using perf::take;
  using J = perf::Json;
  try {
    const std::filesystem::path root(path.toStdU16String());
    take(library::Library::init(root));
    auto catalog = take(catalog::Catalog::open(root, perf::options(true)));
    take(catalog.indexer().rebuild());
    const auto picture = [&](const char* name) {
      std::ifstream in(std::filesystem::path(fixtures.toStdU16String()) / name, std::ios::binary);
      return std::string(std::istreambuf_iterator<char>(in), {});
    };
    const auto jpg = picture("base.jpg"), png = picture("reference-0.png");
    if (jpg.empty() || png.empty()) return false;
    std::vector<std::string> ids;
    auto uuid = [] { return Uuid::v4().to_string(); };
    for (unsigned i = 0; i < 4; ++i) {
      auto a = perf::asset({}, i);
      ids.push_back(a.id);
      a.metadata = {{"title", "Chair " + std::to_string(i)}, {"description", "Oak dining chair"},
                    {"authors", J::array({J{{"name", "Ada"}, {"role", "designer"}, {"id", uuid()}}})},
                    {"tags", {"Wood", i ? "Brown" : "Oak"}},
                    {"categories", J::array({J{{"path", {"Furniture", "Seats"}}}})},
                    {"license", {{"name", "Synthetic"}}}, {"dates", {{"published", "2026-01-01"}}},
                    {"links", J::array({J{{"url", "https://example.invalid/chair"}, {"rel", "source"}}})}};
      const auto modelId = uuid();
      if (editor && i == 2) {
        for (auto tag : {"Studio", "Office", "Low", "Seat", "Indoor", "Small", "Classic", "Home", "Craft", "Matte",
                         "Solid", "Desk", "Warm", "Dining", "Natural", "Light", "CAD",
                         "Handcrafted wooden chair with a curved seat and exceptionally long descriptive name"})
          a.metadata["tags"].push_back(tag);
      }
      if (editor)
        a.metadata["license"] = {{"name", "MIT"}, {"spdx", "MIT"}, {"notice", "Studio"},
                                 {"url", "https://example.invalid/terms"}, {"file_ref", modelId}};
      if (extended && i == 1) a.metadata = {{"title", "Chair 1"}};
      a.files = {{"chair.obj", modelId, "v 0 0 0"}, {"front.jpg", uuid(), jpg}, {"side.png", uuid(), png},
                 {"large.jpg", uuid(), jpg + std::string(100000,'x')}};
      if (large && !i)
        while (a.files.size() < 10000)
          a.files.push_back({"mesh-" + std::to_string(a.files.size()) + ".obj", uuid(), "v 1 0 0"});
      if (interleave) {
        std::swap(a.files[0], a.files[1]);
        a.files[1].path = "middle.obj";
      }
      const auto object = uuid();
      a.origin = {{"sources",J::array({J{{"id",uuid()},{"kind","archive"},{"name","Studio"}}})}};
      a.objects = J::array({J{{"id",object},{"kind","archive"},{"container","zip"},{"name","chair.zip"}}});
      a.entries = J::array();
      for (const auto& f : a.files)
        a.entries.push_back({{"id",uuid()},{"object_id",object},{"entry_kind","file"},{"path",f.path},
                             {"result","included"},{"size_bytes",std::to_string(f.bytes.size())},{"file_id",f.id}});
      if (interleave) {
        a.files.front().path = "front~12345678.jpg";
        auto& entry = a.entries.front();
        entry["path"] = std::string(205, 'p') + "/<b>деталь🔥\n\u202e.jpg";
        entry["result"] = "included_renamed";
        entry["rename_reason"] = "path_too_long";
        auto alias = entry;
        alias["id"] = uuid();
        alias["path"] = "other/alias.jpg";
        a.entries.push_back(std::move(alias));
      }
      perf::create(catalog, a, root / "scratch");
    }
    if (large) return true;  // Timing needs no metadata edits on the large ZIP.
    metadata::Service service(catalog);
    J def{{"name", "Height"}, {"type", "decimal"}, {"dimension", "length"}, {"scopes", {"asset"}}};
    std::string field = take(service.execute({"field","define","",{{"value",def}},{},{}}))["object"]["id"];
    take(service.execute({"field","set",ids.front(),{{"field",field},{"value","820"},{"unit","mm"}},{},{}}));
    if (editor) {
      J date{{"name", "Deadline"}, {"type", "date"}, {"scopes", {"asset"}}};
      take(service.execute({"field","define","",{{"value",date}},{},{}}));
    }
    if (extended) {
      for (const auto* type : {"string", "text", "integer", "boolean", "datetime", "enum", "multi_enum", "url", "file_ref"}) {
        J definition{{"name", type}, {"type", type}, {"scopes", {"asset"}}};
        if (std::string_view(type).ends_with("enum"))
          definition["options"] = J::array({J{{"id", "resin"}, {"label", "Resin"}}, J{{"id", "wood"}, {"label", "Wood"}}});
        take(service.execute({"field","define","",{{"value",definition}},{},{}}));
      }
    }
    auto db = db::Connection::borrow(catalog.library().database(library::DatabaseKind::index));
    take(db.exec("UPDATE assets SET health='corrupt',stream_damage=1 WHERE asset_id='"+ids.back()+"'"));
    auto insert = take(db.prepare(R"sql(INSERT INTO suggestions
      (id,asset_id,owner_scope,owner_id,target_json,value_json,handler,handler_version,basis,confidence,
       content_key,candidate_key,basis_key,created_at,state)
      VALUES(1,?1,'asset',?1,'{"kind":"standard","field":"tags"}','["Handmade"]','test','1',
        '{}','0.7','content','candidate','basis','now','open'))sql"));
    take(insert.bind(1, ids.front()));
    take(insert.step());
    if (proposals) {
      auto more = take(db.prepare(R"sql(INSERT INTO suggestions
        (id,asset_id,owner_scope,owner_id,target_json,value_json,handler,handler_version,basis,confidence,
         content_key,candidate_key,basis_key,created_at,state)
        VALUES(?1,?2,'asset',?2,?3,?4,'fixture','2','{"method":"content_analysis"}','0.8','c',?5,'b','now','open'))sql"));
      auto suggest = [&](int n, J target, J value) {
        take(more.reset());
        take(more.bind(1, static_cast<std::int64_t>(n)));
        take(more.bind(2, ids.front()));
        take(more.bind(3, target.dump()));
        take(more.bind(4, value.dump()));
        take(more.bind(5, std::to_string(n)));
        take(more.step());
      };
      suggest(2, {{"kind", "standard"}, {"field", "title"}}, "Suggested chair");
      suggest(3, {{"kind", "standard"}, {"field", "description"}}, "Proposed description");
      suggest(4, {{"kind", "custom"}, {"field_id", field}}, {{"value", "100"}});
      suggest(5, {{"kind", "self"}}, "Example");
    }
    return true;
  } catch (const std::exception& e) {
    std::cerr << e.what() << std::endl;
    return false;
  }
}
