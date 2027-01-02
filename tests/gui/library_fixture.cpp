#include "am/application/metadata_service.hpp"
#include "am/storage/db/sqlite.hpp"
#include "am/application/job_service.hpp"
#include <iostream>
#ifdef AM_WITH_RENDER3D
#include "../support/three_mf.hpp"
#endif
#include "am/foundation/uuid.hpp"
#include <QCoreApplication>
#include <QBuffer>
#include <QPainter>

// Test-process entry points. Only these synthetic libraries bypass production
// volume classification so the same writer tests run on Linux.
int libraryFixture(const QString& mode, const QString& path, const QString& asset) {
  am::library::OpenOptions options;
  options.capabilities.emplace();
  options.capabilities->mode = am::repository::StorageMode::full;
  options.capabilities->filesystem = "synthetic test volume";
  if (mode == "--interrupt-change" || mode == "--interrupt-batch") {
    // The ZIP is committed and the journal entry gone, but its projection is still old.
    am::catalog::IndexerHooks hooks;
    hooks.before_update = [](std::string_view) -> am::Result<void> {
      std::cout << "committed" << std::endl;
      std::cin.get();
      return {};
    };
    auto writer = am::catalog::Catalog::open(path.toStdU16String(), options, hooks);
    if (!writer) return 1;
    auto rows = writer->indexer().list(false);
    if (!rows || rows->empty()) return 2;
    am::repository::ChangeRequest change;
    change.ref = {writer->library().config().library_id, rows->front().asset_id};
    change.expected_rev = rows->front().revision;
    am::repository::SetMetadata title;
    title.field = "title";
    title.value.emplace("Recovered chair");
    change.ops.emplace_back(title);
    if (mode == "--interrupt-change") return writer->change(change) ? 0 : 3;
    am::catalog::OnlineRebuildOptions build;
    build.batch_size = 1;
    build.checkpoint = [&](std::string_view stage) {
      if (stage == "batch") (void)writer->change(change);
    };
    return writer->rebuild_online(build) ? 0 : 4;
  }
  if (mode == "--raw-owner") {
    // Lock without opening Catalog, which would refresh the projection.
    auto lib = am::library::Library::open(path.toStdU16String(), options);
    if (!lib) return 1;
    std::cout << "locked" << std::endl;
    std::cin.get();
    return 0;
  }
  if (mode == "--interrupt-job") {
    am::application::JobServiceOptions jobs;
    std::string id;
    jobs.rebuild_progress = [&](std::size_t done, std::stop_token) {
      if (done != 1) return;
      std::cout << id << std::endl;
      std::cin.get();
    };
    auto queue = am::application::JobService::open(path.toStdU16String(), jobs, options);
    if (!queue) return 1;
    auto job = queue->enqueue({"library.rebuild"});
    if (!job) return 2;
    id = job->job_id;
    return queue->run() ? 0 : 3;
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
bool attentionFixture(const QString& path, bool marked) {
  auto user = am::db::Connection::open((path + "/.am/userdata.sqlite").toStdU16String());
  if (!user) return false;
  if (!marked) {
    auto rows = user->prepare("SELECT 1 FROM attention_marks");
    if (!rows) return false;
    auto step = rows->step();
    return step && *step == am::db::Step::done;
  }
  auto attach = user->prepare("ATTACH DATABASE ? AS catalog");
  return attach && attach->bind(1, (path + "/.am/index.sqlite").toStdString()) && attach->step() &&
         user->exec("INSERT INTO attention_marks SELECT asset_id, NULL, '2026', '2026' FROM catalog.assets");
}
QString attentionNoteFixture(const QString& path) {
  auto user = am::db::Connection::open((path + "/.am/userdata.sqlite").toStdU16String());
  if (!user) return "no database";
  auto row = user->prepare("SELECT coalesce(max(note),'') FROM attention_marks");
  if (!row || !row->step()) return "no rows";
  auto text = row->text(0);
  return text ? QString::fromStdString(*text) : "no text";
}
bool savedSearchFixture(const QString& path) {
  auto db = am::db::Connection::open((path + "/.am/userdata.sqlite").toStdU16String());
  return db && db->exec(R"(INSERT INTO saved_searches(search_id,name,query_json,created_at,updated_at) VALUES
    ('s1','Old','{"v":1,"where":{"field":"health","op":"eq","value":"ok"}}','2026','2026'),
    ('s2','Pending','{"v":2,"where":{"field":"review","op":"eq","value":"pending"}}','2026','2026'),
    ('s3','Future','{"v":4,"where":null}','2026','2026'),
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
#include "../support/project_pictures.hpp"

#ifdef AM_WITH_RENDER3D
bool projectFixture(const QString& path, bool sensitive) {
  namespace mf = three_mf_test;
  using namespace pictures_test;
  try {
    auto root = std::filesystem::path(path.toStdU16String());
    perf::take(am::library::Library::init(root));
    auto writer = perf::take(am::catalog::Catalog::open(root,perf::options(true)));
    perf::take(writer.indexer().rebuild());
    auto uuid = [] { return am::Uuid::v4().to_string(); };
    auto package = [](const std::string& data) {
      return mf::package({{"3D/3dmodel.model",mf::model()},{"Metadata/plate_1.png",data}});
    };
    auto corrupt = png();
    corrupt.back() ^= 1;
    auto add = [&](int i, std::string title, std::vector<perf::File> files) {
      auto a = perf::asset({},i);
      a.files = std::move(files);
      a.metadata = {{"title",title}};
      if (sensitive) a.metadata["tags"] = {"NsFw"};
      perf::create(writer,a,root/"scratch");
    };
    add(0,"A Mixed",{{"desk.3mf",uuid(),package(png(7))},{"none.3mf",uuid(),mf::project(mf::model())},
        {"stand.lys",uuid(),"project"+png(4)},{"empty.lys",uuid(),"nothing"},
        {"model.blend1",uuid(),gzip(blend())},{"part.gcode",uuid(),gcode(jpeg(),1,"thumbnail_JPG")},
        {"front.png",uuid(),png(8)},{"old.blend",uuid(),"BLENDER17-5000000"},
        {"back.png",uuid(),png(9)}});
    add(1,"B Plate",{{"plate.3mf",uuid(),package(png(6))}});
    add(2,"C Missing",{{"bare.3mf",uuid(),mf::project(mf::model())}});
    add(3,"D Damaged",{{"bad.3mf",uuid(),package(corrupt)}});
    add(4,"E Project",{{"first.lys",uuid(),png(5)+"tail"}});
    return true;
  } catch (...) { return false; }
}
#endif


QString textFixture(const QString& path, const QString& fixtures, bool other, bool damage) {
  try {
    const auto root = std::filesystem::path(path.toStdU16String());
    auto library = perf::take(am::library::Library::init(root)).library_id;
    auto writer = perf::take(am::catalog::Catalog::open(root,perf::options(true)));
    perf::take(writer.indexer().rebuild());
    auto uuid = [] { return am::Uuid::v4().to_string(); };
    std::ifstream image(std::filesystem::path(fixtures.toStdU16String()) / "base.jpg",std::ios::binary);
    if (!image) return {};
    auto mixed = perf::asset({},0);
    mixed.metadata = {{"title","Workshop helmet"}};
    mixed.files = {{"README.txt",uuid(),"\xef\xbb\xbfWorkshop helmet\n\nPrint settings\n  Layer height  0.05 mm"},
                   {"helmet.stl",uuid(),"solid a\nfacet normal 0 0 1\nouter loop\nvertex 0 0 0\nvertex 10 0 0\n"
                                       "vertex 0 20 0\nendloop\nendfacet\nendsolid a\n"},
                   {"front.jpg",uuid(),std::string(std::istreambuf_iterator<char>(image),{})},
                   {"LICENSE.MD",uuid(),"# License\n<b>plain</b> [link](https://example.invalid/)"},
                   {"assembly.pdf",uuid(),"manual"},{"demo.mp4",uuid(),"video"},{"helmet.lys",uuid(),"project"},
                   {"saved.lys",uuid(),pictures_test::png()},
                   {"example.url",uuid(),"link"},{"broken.jpg",uuid(),"not a picture"}};
    perf::create(writer,mixed,root / "scratch");
    auto text = perf::asset({},1);
    text.metadata = {{"title","Instructions"}};
    text.files = {{"README",uuid(),other ? "Other library" : "First line"},
                  {"license",uuid(),std::string("\xff\xfe\x41\0",4)},
                  {"COPYING",uuid(),"\xef\xf0\xe8\xe2\xe5\xf2"},
                  {"empty.txt",uuid(),""},{"binary.txt",uuid(),std::string("A\0B",3)},
                  {"large.txt",uuid(),std::string(1048575,'a') + "Жend"},
                  {"broken.txt",uuid(),"\xfe\xff\xd8\x01"}};
    if (damage) text.files.push_back({"damaged.txt",uuid(),"Synthetic entry"});
    perf::create(writer,text,root / "scratch");
    if (damage) {
      // Corrupt only the synthetic entry, leaving the manifest readable.
      std::streamoff offset = -1;
      {
        auto snap = perf::take(writer.library().assets().snapshot({library,text.id}));
        for (const auto& entry : snap.archive().entries())
          if (entry.raw_name.ends_with("/damaged.txt")) offset = static_cast<std::streamoff>(entry.data_offset);
      }
      const auto zip = root / "assets" / text.id.substr(text.id.size()-2) / (text.id+".zip");
      std::fstream file(zip,std::ios::binary | std::ios::in | std::ios::out);
      if (offset < 0 || !file.seekg(offset)) return {};
      const auto b = file.get();
      if (b < 0 || !file.seekp(offset).put(static_cast<char>(b ^ 1))) return {};
    }
    auto trash = perf::asset({},2);
    trash.metadata = {{"title","Old notes"}};
    trash.files = {{"notes.md",uuid(),"In Trash"}};
    perf::create(writer,trash,root / "scratch");
    perf::take(writer.trash({library,trash.id}));
    return QString::fromStdString(library);
  } catch (const std::exception& ex) {
    std::cerr << ex.what() << std::endl;
    return {};
  }
}

QString copyFixture(const QString& path, const QString& fixtures) {
  try {
    const auto root = std::filesystem::path(path.toStdU16String());
    auto library = perf::take(am::library::Library::init(root)).library_id;
    auto writer = perf::take(am::catalog::Catalog::open(root,perf::options(true)));
    perf::take(writer.indexer().rebuild());
    auto uuid = [] { return am::Uuid::v4().to_string(); };
    auto asset = perf::asset({},0);
    asset.metadata = {{"title","Tower"}};
    std::ifstream image(std::filesystem::path(fixtures.toStdU16String()) / "base.jpg",std::ios::binary);
    if (!image) return {};
    asset.files = {{"tower.lys",uuid(),"original"},{"tower.stl",uuid(),"solid test"},
                   {"cover.jpg",uuid(),std::string(std::istreambuf_iterator<char>(image),{})},
                   {"example.lys",uuid(),"MZ test"},{"example.cmd.lys",uuid(),"text"}};
    perf::create(writer,asset,root / "scratch");
    auto trash = perf::asset({},1);
    trash.metadata = {{"title","Old tower"}};
    trash.files = {{"old.lys",uuid(),"original"}};
    perf::create(writer,trash,root / "scratch");
    perf::take(writer.trash({library,trash.id}));
    return QString::fromStdString(library);
  } catch (const std::exception& ex) {
    std::cerr << ex.what() << std::endl;
    return {};
  }
}

// Mirrors CatalogThumbnail's legacy, extension-only input. A new Add Files
// job would detect the JPEG signature and make this cover pinnable.
bool untypedImageFixture(const QString& path, const QString& fixtures) {
  try {
    const auto root = std::filesystem::path(path.toStdU16String());
    perf::take(am::library::Library::init(root));
    auto writer = perf::take(am::catalog::Catalog::open(root, perf::options(true)));
    perf::take(writer.indexer().rebuild());
    auto asset = perf::asset({}, 0);
    std::ifstream image(std::filesystem::path(fixtures.toStdU16String()) / "base.jpg", std::ios::binary);
    if (!image) return false;
    asset.files = {{"image.dat", am::Uuid::v4().to_string(), std::string(std::istreambuf_iterator<char>(image), {})}};
    perf::create(writer, asset, root / "scratch");
    return true;
  } catch (const std::exception&) {
    return false;
  }
}

QString seedFavorites(const QString& path) {
  auto catalog = am::catalog::Catalog::open(path.toStdU16String(), perf::options(true));
  if (!catalog) return {};
  auto rows = catalog->indexer().list(false);
  if (!rows || rows->empty()) return {};
  am::metadata::Service service(*catalog);
  am::metadata::Request add;
  add.group = "collection";
  add.action = "add-assets";
  add.id = "favorites";
  add.args["assets"] = am::metadata::Json::array({rows->front().asset_id});
  auto result = service.execute(add);
  return result ? QString::fromStdString(result->at("object").at("id").get<std::string>()) : QString();
}

// Render the same model from two directions. Different silhouettes and wood
// tones make swapped or stale thumbnails visible during the screen review.
static std::string studioView(unsigned index, bool side, const char* format) {
  const QColor woods[] = {"#bd8955", "#775343", "#d7bb94", "#c69576", "#a6663e", "#deac70"};
  const QColor fabrics[] = {"#426963", "#b6573f", "#41617c", "#577580", "#9f7944", "#657954"};
  const auto wood = woods[index / 6], fabric = fabrics[index % 6];
  const auto model = index % 6;
  QImage image(400, 320, QImage::Format_RGB32);
  image.fill(QColor("#eeeae4"));
  QPainter p(&image);
  p.setRenderHint(QPainter::Antialiasing);
  p.translate(200, 164);
  if (side) p.scale(-1, 1);
  p.setPen(Qt::NoPen);
  p.setBrush(QColor(68, 51, 35, 34));
  p.drawEllipse(QRect(-140, 88, 280, 40));
  const int width = model == 5 ? 100 : model == 4 ? 73 : 56;
  const int height = model == 3 ? -30 : 10;
  for (int offset : {0, 48}) {
    const int y = height - offset / 2;
    p.setPen(QPen(wood.darker(offset ? 150 : 120), 11));
    for (int sign : {-1, 1}) {
      const int x = sign * (width - 9) + offset - 24;
      p.drawLine(x, y, x + 9 * sign, 123 - offset / 2);
      if (offset && model < 3) p.drawLine(x, y, x + 6, -106);
    }
  }
  p.setPen(Qt::NoPen);
  if (model != 3 && model != 5) {
    p.setBrush(model == 2 ? wood : fabric);
    const int y = model == 4 ? -88 : -118;
    p.drawRoundedRect(24 - width, y, 2 * width, model == 1 ? 44 : model == 2 ? 28 : 105, 9, 9);
  }
  p.setBrush(wood.darker(130));
  p.drawRect(-width - 24, height, 2 * width, 14);
  p.setBrush(wood.darker(155));
  p.drawPolygon(QPolygon{{width - 24, height}, {width + 24, height - 24},
                          {width + 24, height - 10}, {width - 24, height + 14}});
  p.setBrush(model == 2 || model == 5 ? wood : fabric.lighter(125));
  p.drawPolygon(QPolygon{{-width - 24, height}, {24 - width, height - 24},
                          {24 + width, height - 24}, {width - 24, height}});
  p.end();
  QBuffer bytes;
  if (!bytes.open(QIODevice::WriteOnly) || !image.save(&bytes, format)) return {};
  return bytes.data().toStdString();
}

static bool populateViewer(const QString& path, const QString& fixtures, bool interleave, bool proposals,
                           bool large, bool editor, bool extended, bool studio, bool shapes = false, bool sources = false) {
  using namespace am;
  using perf::take;
  using J = perf::Json;
  try {
    const std::filesystem::path root(path.toStdU16String());
    library::InitOptions init;
    if (studio) init.name = "Design studio";
    take(library::Library::init(root, init));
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
    for (unsigned i = 0; i < (studio ? 36u : 4u); ++i) {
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
      a.files = {{editor ? "chair.obj" : "chair.fbx", modelId, "v 0 0 0"}, {"front.jpg", uuid(), jpg}, {"side.png", uuid(), png},
                 {"large.jpg", uuid(), jpg + std::string(100000,'x')}};
      if (studio) {
        const std::string shape[] = {"Shell chair", "Dining chair", "Folding chair", "Counter stool", "Recliner", "Bench"};
        const std::string wood[] = {"Oak", "Walnut", "Ash", "Beech", "Acacia", "Maple"};
        const auto& material = wood[i / 6];
        auto title = shape[i % 6] + " · " + material;
        if (i == 0) title = "Дуб · 木";
        if (i % 7 == 1) title += " — full assembly with interchangeable legs, two upholstery options and fasteners";
        a.metadata["title"] = title;
        a.metadata["tags"] = {"Seating", material, i % 2 ? "Natural" : "Matte", i < 6 ? "Дуб" : "Studio"};
        a.metadata["description"] = material + " frame, 45 cm seat height";
        a.files[1].bytes = studioView(i, false, "JPEG");
        a.files[2].bytes = studioView(i, true, "PNG");
        if (a.files[1].bytes.empty() || a.files[2].bytes.empty()) return false;
        a.files[3].bytes = a.files[1].bytes;
        if (!i) {
          a.files.push_back({"README.txt",uuid(),"Oak chair\n\nAssembly\n  Attach the seat to the frame.\n  Tighten the four screws."});
          a.files.push_back({"LICENSE.md",uuid(),"For personal use."});
          a.files.push_back({"assembly.pdf",uuid(),"Synthetic manual"});
          a.files.push_back({"chair.lys",uuid(),"project"+studioView(i,true,"PNG")});
          a.files.push_back({"draft.lys",uuid(),"project"});
        }
      }
      if (shapes) {
        const QSize sizes[] = {{320, 80}, {80, 320}, {2, 2}};
        a.files.resize(1);
        if (i < 3) {
          QImage image(sizes[i], QImage::Format_RGB32);
          image.fill(Qt::blue);
          QBuffer encoded;
          if (!encoded.open(QIODevice::WriteOnly) || !image.save(&encoded, "PNG")) return false;
          a.files.push_back({"preview.png", uuid(), encoded.data().toStdString()});
        }
      }
      if (large && !i)
        while (a.files.size() < 10000)
          a.files.push_back({"mesh-" + std::to_string(a.files.size()) + ".obj", uuid(), "v 1 0 0"});
      if (interleave) {
        std::swap(a.files[0], a.files[1]);
        a.files[1].path = "middle.fbx";
      }
      const auto object = uuid();
      a.origin = {{"sources",J::array({J{{"id",uuid()},{"kind","archive"},{"name","Studio"}}})}};
      if (sources) {
        const auto source = uuid();
        const auto claim = [&](J target) {
          return J{{"id", uuid()}, {"target", target}, {"relation", "supports_selected"},
                   {"method", "directory_inference"}, {"created_at", "2026-12-21T00:00:00Z"}};
        };
        if (i < 2) {
          a.origin["sources"].push_back({{"id", source}, {"kind", "telegram_channel"}, {"name", "PrintLab"},
              {"url", "https://t.me/PrintLab"}, {"claims", J::array({claim({{"kind","self"}})})}});
          if (!i) {
            auto title = claim({{"kind","standard"},{"field","title"}});
            title["evidence"] = J::array({J{{"source_id",source}}});
            a.metadata["claims"] = J::array({title});
          }
        } else if (i == 2) {
          for (int n = 0; n < 80; ++n)
            a.origin["sources"].push_back({{"id",uuid()},{"kind","person"},{"name","Maker " + std::to_string(n)}});
        }
      }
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
    if (shapes) return true;
    if (large) return true;  // Timing needs no metadata edits on the large ZIP.
    metadata::Service service(catalog);
    J def{{"name", "Height"}, {"type", "decimal"}, {"dimension", "length"}, {"scopes", {"asset"}}};
    std::string field = take(service.execute({"field","define","",{{"value",def}},{},{}}))["object"]["id"];
    take(service.execute({"field","set",ids.front(),{{"field",field},{"value","820"},{"unit","mm"}},{},{}}));
    if (editor) {
      J date{{"name", "Deadline"}, {"type", "date"}, {"scopes", {"asset"}}};
      take(service.execute({"field","define","",{{"value",date}},{},{}}));
    }
    if (extended && proposals) {
      for (int n = 0; n < 9; ++n) {
        J extra{{"name", "Very long custom field " + std::string(90, 'x') + std::to_string(n)},
                {"type", "string"}, {"scopes", {"asset"}}};
        take(service.execute({"field","define","",{{"value",extra}},{},{}}));
      }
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
      if (extended) for (int n = 6; n <= 10; ++n)
        suggest(n, {{"kind", "standard"}, {"field", "title"}}, "Design " + std::to_string(n));
    }
    return true;
  } catch (const std::exception& e) {
    std::cerr << e.what() << std::endl;
    return false;
  }
}

bool viewerFixture(const QString& path, const QString& fixtures, bool interleave, bool proposals, bool large,
                   bool editor, bool extended) {
  return populateViewer(path, fixtures, interleave, proposals, large, editor, extended, false);
}

bool sourcesFixture(const QString& path, const QString& fixtures) {
  return populateViewer(path, fixtures, false, false, false, false, false, false, false, true);
}

bool previewShapesFixture(const QString& path, const QString& fixtures) {
  return populateViewer(path, fixtures, false, false, false, false, false, false, true);
}

bool studioFixture(const QString& path, const QString& fixtures) {
  return populateViewer(path, fixtures, false, false, false, true, true, true);
}

#include <cmath>
#include <numbers>
#include <cstring>
#include <utility>
#include <vector>
#include <fstream>
#include <iterator>
#include <stdexcept>

// Closed fluted vessel with a lip, a hollow interior and a solid base.
static std::string vessel() {
  using Point = std::array<float,3>;
  constexpr int segments = 96;
  std::string stl(84, '\0');
  auto face = [&](Point a, Point b, Point c) {
    stl.append(12, '\0');
    for (const auto& point : {a,b,c}) stl.append(reinterpret_cast<const char*>(point.data()), 12);
    stl.append(2, '\0');
  };
  auto ring = [](int i, double z, double radius) {
    const double angle = (i % segments) * 2. * std::numbers::pi / segments;
    const double r = radius * (1 + .061 * std::cos(12 * angle + z * .048));
    return Point{float(r * std::cos(angle)), float(r * std::sin(angle)), float(z)};
  };
  const double profile[][2] = {{0,0},{0,27},{3,29},{18,32},{35,38},{47,40},{60,39},{76,32},{92,23},{106,20},
                               {116,22},{122,26},{124,26},{124,23},{119,20},{106,17},{92,20},{76,29},
                               {60,36},{47,37},{35,35},{18,29},{5,26},{5,0}};
  for (std::size_t j=1; j<std::size(profile); ++j) {
    const auto [z,r] = profile[j-1];
    const auto [h,s] = profile[j];
    for (int i=0; i<segments; ++i) {
      const auto a=ring(i,z,r), b=ring(i+1,z,r), c=ring(i,h,s), d=ring(i+1,h,s);
      if (r) face(a,b,c);
      if (s) face(b,d,c);
    }
  }
  auto n = std::uint32_t((stl.size() - 84) / 50);
  std::memcpy(stl.data()+80,&n,4);
  return stl;
}

#ifdef AM_WITH_RENDER3D
bool surfaceFixture(const QString& path, bool obj, bool threeMf) {
  try {
    const auto root = std::filesystem::path(path.toStdU16String());
    perf::take(am::library::Library::init(root));
    auto writer = perf::take(am::catalog::Catalog::open(root, perf::options(true)));
    perf::take(writer.indexer().rebuild());
    const auto uuid = [] { return am::Uuid::v4().to_string(); };
    // Reuse the synthetic vessel's triangle corners to exercise binary PLY.
    const auto mesh = vessel();
    const auto n = (mesh.size() - 84) / 50;
    std::string scan = "ply\nformat binary_little_endian 1.0\nelement vertex " + std::to_string(3*n)
        + "\nproperty float x\nproperty float y\nproperty float z\nelement face " + std::to_string(n)
        + "\nproperty list uchar uint vertex_indices\nend_header\n";
    for (std::size_t i = 0; i < n; ++i) scan.append(mesh,84 + 50*i + 12,36);
    for (std::uint32_t i = 0; i < n; ++i) {
      scan.push_back(3);
      for (auto id : {3*i,3*i+1,3*i+2}) scan.append(reinterpret_cast<const char*>(&id),4);
    }
    const std::string small = "solid a\nfacet normal 0 0 1 outer loop vertex 0 0 0 vertex 1 0 0 vertex 0 1 0 "
                              "endloop endfacet\nendsolid a\n";
    int index = 0;
    auto add = [&](const char* title, std::vector<perf::File> files) {
      auto asset = perf::asset({},index++);
      asset.metadata = {{"title",title}};
      asset.files = std::move(files);
      perf::create(writer,asset,root / "scratch");
    };
    if (threeMf) {
      namespace mf = three_mf_test;
      std::string body = "<mesh><vertices>";
      std::string faces = "<triangles>";
      for (std::size_t i = 0; i < n; ++i) {
        for (int corner = 0; corner < 3; ++corner) {
          float p[3];
          std::memcpy(p,mesh.data()+84+50*i+12+12*corner,sizeof(p));
          body += "<vertex";
          for (int j=0; j<3; ++j)
            body += std::string(" ") + "xyz"[j] + "=\"" + QByteArray::number(p[j],'g',9).toStdString() + "\"";
          body += "/>";
        }
        faces += "<triangle v1=\"" + std::to_string(3*i) + "\" v2=\"" + std::to_string(3*i+1) +
                 "\" v3=\"" + std::to_string(3*i+2) + "\"/>";
      }
      body += "</vertices>" + faces + "</triangles></mesh>";
      const auto vesselPart = mf::model(mf::object(1,body),"",mf::required);
      const auto layout = mf::model("",mf::item(1,R"( p:path="/3D/Objects/vessel.model")"),mf::required);
      add("A Fluted vessel", {{"vessel.3mf",uuid(),mf::package({{"3D/3dmodel.model",layout},
          {"_rels/.rels",mf::rels("/3D/3dmodel.model")},{"3D/Objects/vessel.model",vesselPart}})}});
      const auto plate = mf::project(mf::model(mf::object(1),mf::item(1),R"( unit="centimeter")"));
      add("B Mixed formats", {{"plate.3mf",uuid(),plate},{"plate.obj",uuid(),"v 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 3\n"}});
      add("C Invalid", {{"broken.3MF",uuid(),"broken"}});
      add("D Sliced", {{"empty.gcode.3mf",uuid(),mf::package({})}});
      auto required = mf::model(mf::object(1),mf::item(1),R"( xmlns:x="urn:unknown" requiredextensions="x")");
      add("E Extension", {{"extension.3mf",uuid(),mf::project(required)}});
      return true;
    }
    if (obj) {
      std::string surface = "mtllib missing.mtl\nusemtl porcelain\n";
      for (std::size_t i = 0; i < n; ++i) {
        for (int corner = 0; corner < 3; ++corner) {
          float p[3];
          std::memcpy(p,mesh.data()+84+50*i+12+12*corner,sizeof(p));
          surface += "v";
          for (float value : p) surface += " " + QByteArray::number(value,'g',9).toStdString();
          surface += '\n';
        }
        surface += "f -3 -2 -1\n";
      }
      const std::string plate = "v 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 3\n";
      const std::string ply = "ply\nformat ascii 1.0\nelement vertex 3\nproperty float x\nproperty float y\n"
          "property float z\nelement face 1\nproperty list uchar int vertex_indices\nend_header\n"
          "0 0 0 1 0 0 0 1 0 3 0 1 2\n";
      add("A Fluted vessel", {{"vessel.obj",uuid(),surface}});
      add("B Mixed formats", {{"damaged.obj",uuid(),std::string(1000,'x')},{"plate.ply",uuid(),ply}});
      add("C Curves", {{"curve.OBJ",uuid(),"v 0 0 0\ncurv 0 1 1\n"}});
      add("D Same plate", {{"plate.obj",uuid(),plate},{"plate.ply",uuid(),ply},{"plate.stl",uuid(),small}});
      return true;
    }
    add("A Fluted vessel", {{"vessel.ply",uuid(),scan}});
    add("B Mixed formats", {{"damaged.ply",uuid(),std::string(scan.size(),'x')},
                            {"plate.stl",uuid(),small},{"vase.stl",uuid(),mesh}});
    add("C Point cloud", {{"cloud.PLY",uuid(),"ply\nformat ascii 1.0\nelement vertex 1\n"
                                        "property float x\nproperty float y\nproperty float z\nend_header\n0 0 0"}});
    return true;
  } catch (const std::exception& ex) {
    std::cerr << ex.what() << std::endl;
    return false;
  }
}
#endif

bool modelFixture(const QString& path, const QString& fixtures) {
  try {
    const auto root = std::filesystem::path(path.toStdU16String());
    perf::take(am::library::Library::init(root));
    auto writer = perf::take(am::catalog::Catalog::open(root, perf::options(true)));
    perf::take(writer.indexer().rebuild());
    auto uuid = [] { return am::Uuid::v4().to_string(); };
    auto first = perf::asset({},0);
    first.metadata = {{"title","Fluted vase"},{"description","Twisted porcelain vase"},{"tags",{"Ceramics","Vases"}}};
    std::ifstream image(std::filesystem::path(fixtures.toStdU16String()) / "base.jpg", std::ios::binary);
    if (!image) return false;
    first.files = {{"cover.jpg", uuid(), std::string(std::istreambuf_iterator<char>(image), {})},
                   {"fluted_vase.stl", uuid(), vessel()}, {"layout.fbx", uuid(), "v 0 0 0"}};
    const std::string facet = "solid a\nfacet normal 0 0 1 outer loop vertex 0 0 0 vertex 10 0 0 vertex 0 20 0 "
                              "endloop endfacet\nendsolid a\n";
    for (int i=2; i<=20; ++i) first.files.push_back({"base_" + std::to_string(i) + ".stl", uuid(), facet});
    auto second = perf::asset({},1);
    second.metadata = {{"title","Spare part"}};
    second.files = {{"plate.STL",uuid(),facet},{"broken.stl",uuid(),"solid"}};
    perf::create(writer, first, root / "scratch");
    perf::create(writer, second, root / "scratch");
    return true;
  } catch (const std::exception& ex) {
    std::cerr << ex.what() << std::endl;
    return false;
  }
}

bool thumbnailFixture(const QString& path, const QString& fixtures) {
  try {
    const auto root = std::filesystem::path(path.toStdU16String());
    const auto library = perf::take(am::library::Library::init(root)).library_id;
    auto writer = perf::take(am::catalog::Catalog::open(root, perf::options(true)));
    perf::take(writer.indexer().rebuild());
    auto uuid = [] { return am::Uuid::v4().to_string(); };
    auto read = [&](const char* name) {
      std::ifstream in(std::filesystem::path(fixtures.toStdU16String()) / name, std::ios::binary);
      if (!in) throw std::runtime_error("Missing image fixture");
      return std::string(std::istreambuf_iterator<char>(in), {});
    };
    int index = 0;
    auto add = [&](const char* title, std::vector<perf::File> files) {
      auto asset = perf::asset({}, index++);
      asset.metadata = {{"title", title}};
      asset.files = std::move(files);
      perf::create(writer, asset, root / "scratch");
      return asset.id;
    };
    const auto mesh = vessel();
    const std::string small = "solid b\nfacet normal 0 0 1 outer loop vertex 0 0 0 vertex 1 0 0 vertex 0 1 0 "
                              "endloop endfacet\nendsolid b\n";
    add("A Mountain", {{"image.jpg", uuid(), read("base.jpg")}, {"part.stl", uuid(), mesh}});
    add("B Fluted vase", {{"vase.stl", uuid(), mesh}});
    add("C Broken scan", {{"largest.stl", uuid(), std::string(512, 'X')}, {"small.stl", uuid(), small}});
    add("D Wide plate", {{"unsupported.tiff", uuid(), read("unsupported.tiff")},
                         {"photo.jpg", uuid(), read("corrupt.jpg")}, {"part.stl", uuid(), small}});
    add("E Large scan", {{"large.stl", uuid(), mesh + std::string(1 << 20, ' ')}});
    am::repository::CreateRequest empty;
    empty.asset_id = uuid();
    empty.op_id = uuid();
    empty.metadata = perf::Json{{"title", "F Empty"}};
    perf::take(writer.create(empty));
    auto trash = add("G Spare", {{"spare.stl", uuid(), small}});
    perf::take(writer.trash({library, trash}));
    return true;
  } catch (const std::exception& ex) {
    std::cerr << ex.what() << std::endl;
    return false;
  }
}

#ifdef AM_WITH_RENDER3D
// Two indexed grids and two disconnected triangle soups, distinct even at the same size.
static std::string organizer() {
  std::string stl(84, '\0');
  auto box = [&](float x, float y, float z, float X, float Y, float Z) {
    const float p[][3]{{x,y,z},{X,y,z},{X,Y,z},{x,Y,z},{x,y,Z},{X,y,Z},{X,Y,Z},{x,Y,Z}};
    const int sides[][4]{{4,5,6,7},{0,3,2,1},{0,1,5,4},{1,2,6,5},{2,3,7,6},{3,0,4,7}};
    for (const auto& side : sides)
      for (int i : {1,2}) {
        const auto start = stl.size();
        stl.resize(start + 50);
        for (int j : {0,i,i+1}) {
          const int slot = j == 0 ? 0 : j - i + 1;
          std::memcpy(stl.data() + start + 12 + 12 * slot, p[side[j]], 12);
        }
      }
  };
  box(-60,-40,0,60,40,3);
  box(-60,-40,3,60,-37,30);
  box(-60,37,3,60,40,30);
  box(-60,-37,3,-57,37,30);
  box(57,-37,3,60,37,30);
  box(-22,-37,3,-19,37,26);
  box(18,-37,3,21,37,26);
  box(21,-1,3,57,2,26);
  box(-57,8,3,-22,11,26);
  const auto count = std::uint32_t((stl.size() - 84) / 50);
  std::memcpy(stl.data() + 80, &count, 4);
  return stl;
}

bool thumbnailGrid(const QString& path, std::uint32_t faces) {
  try {
    const auto root = std::filesystem::path(path.toStdU16String());
    perf::take(am::library::Library::init(root));
    auto writer = perf::take(am::catalog::Catalog::open(root, perf::options(true)));
    perf::take(writer.indexer().rebuild());
    for (int sample = 0; sample < 4; ++sample) {
      std::string stl(84 + std::size_t(faces) * 50, '\0');
      std::memcpy(stl.data() + 80, &faces, 4);
      for (std::uint32_t i = 0; i < faces; ++i) {
        const float x = float(i / 2 % 500), y = float(i / 1000);
        const float inset = sample % 2 == 0 ? 0.f : .1f;
        auto* facet = stl.data() + 84 + std::size_t(i) * 50 + 12;
        auto point = [&](float u, float v) {
          const float xyz[]{u, v, float(sample + 1) * std::sin(u * .03f) * std::cos(v * .03f)};
          std::memcpy(facet, xyz, sizeof xyz);
          facet += sizeof xyz;
        };
        if (i % 2) {
          point(x+1, y+1);
          point(x+inset, y+1);
          point(x+1, y+inset);
        } else {
          point(x+inset, y+inset);
          point(x+1-inset, y+inset);
          point(x+inset, y+1-inset);
        }
      }
      if (sample == 0 && qEnvironmentVariableIsSet("AM_ORGANIZER")) stl = organizer();
      auto asset = perf::asset({},sample);
      asset.metadata = {{"title","Grid " + std::to_string(sample)}};
      asset.files.clear();
      asset.files.push_back({sample == 0 && qEnvironmentVariableIsSet("AM_ORGANIZER") ? "organizer.stl" : "grid.stl", am::Uuid::v4().to_string(), std::move(stl)});
      perf::create(writer, asset, root / "scratch");
    }
    return true;
  } catch (const std::exception& e) {
    std::cerr << e.what() << std::endl;
    return false;
  }
}
#endif

// A streamed large source is used only in the explicit volume test.
bool dragFixture(const QString& path, bool large, bool damage) {
  try {
    const auto root = std::filesystem::path(path.toStdU16String());
    const auto library = perf::take(am::library::Library::init(root)).library_id;
    auto writer = perf::take(am::catalog::Catalog::open(root,perf::options(true)));
    perf::take(writer.indexer().rebuild());
    auto uuid = [] { return am::Uuid::v4().to_string(); };
    auto asset = perf::asset({},0);
    asset.metadata = {{"title","Drag selection"}};
    if (large) {
      const auto source = root / "large.stl";
      std::ofstream stream(source,std::ios::binary);
      stream.seekp(1073741824);
      if (!stream.put('X')) return false;
      stream.close();
      am::repository::CreateRequest request;
      request.asset_id = asset.id;
      request.op_id = asset.op;
      request.metadata = asset.metadata;
      am::repository::AddFiles add;
      add.input = {{"id",asset.input},{"mode","strict"},{"imported_at",perf::now()},
                   {"completeness","complete"},{"objects",perf::Json::array()},{"entries",perf::Json::array()}};
      am::repository::FileInput input;
      input.path = "large.stl";
      input.file_id = uuid();
      input.source = source;
      add.files.push_back(std::move(input));
      request.files.push_back(std::move(add));
      perf::take(writer.create(request));
      return true;
    }
    asset.files = {{"one/деталь.stl",uuid(),"first"},{"two/деталь.stl",uuid(),"second"},
                   {"kit.obj",uuid(),"mtllib kit.mtl\n"},{"kit.mtl",uuid(),"map_Kd paint.png\n"},
                   {"paint.png",uuid(),"paint"},{"notes.txt",uuid(),"notes"},
                   {"bad.cmd.stl",uuid(),"script"},{"program.stl",uuid(),"MZ test"},
                   {"broken.stl",uuid(),"damaged"},{"mesh.stl",uuid(),"original"}};
    perf::create(writer,asset,root / "scratch");
    if (!damage) return true;
    std::streamoff offset = -1;
    {
      auto snap = perf::take(writer.library().assets().snapshot({library,asset.id}));
      for (const auto& e : snap.archive().entries())
        if (e.raw_name.ends_with("/broken.stl")) offset = static_cast<std::streamoff>(e.data_offset);
    }
    std::fstream zip(root/"assets"/asset.id.substr(asset.id.size()-2)/(asset.id+".zip"),
                     std::ios::binary|std::ios::in|std::ios::out);
    if (offset < 0 || !zip.seekg(offset)) return false;
    const auto b = zip.get();
    return b >= 0 && bool(zip.seekp(offset).put(static_cast<char>(b ^ 1)));
  } catch (const std::exception& e) { std::cerr << e.what() << std::endl; return false; }
}
