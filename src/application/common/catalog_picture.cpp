#include "am/application/catalog_session.hpp"
#include "project_files.hpp"
#include "preview_digest.hpp"
#ifdef AM_WITH_RENDER3D
#include "catalog_package.hpp"
#endif

#include <algorithm>
#include <mutex>
#include <unordered_map>

namespace am::application {
namespace {
using P = image::PictureLimits;
using Project = image::Project;
using Bytes = std::vector<std::byte>;
Error cancelled() { return Error::make(Errc::cancelled,"Picture cancelled").id("am.cancelled"); }
void check(std::stop_token stop) {
  if (stop.stop_requested()) throw cancelled();
}
Error damaged() {
  return Error::make(Errc::corrupt_data,"Project verification failed").id("am.features.source_changed");
}
Error changed() {
  return Error::make(Errc::conflict,"Project changed").id("am.conflict");
}
template<class T> T take(Result<T> value) {
  if (!value) throw value.error();
  return std::move(*value);
}
struct Candidate {
  const std::string &id, &sha;
  const asset_zip::EntryInfo& entry;
  Project type;
};

Result<image::Reduced> extract(asset_zip::EntryStream& stream, const Candidate& file,
                               image::Limits bounds, std::stop_token stop) {
#ifdef AM_WITH_RENDER3D
  if (file.type == Project::three_mf) {
    auto result = detail::read_package<image::Reduced>(stream,file.entry.uncompressed_size,file.sha,{},stop,{},
        [&](const auto& open, const auto& index, auto, auto token) -> Result<image::Reduced> {
          std::vector<std::string_view> names;
          names.reserve(index.size());
          for (const auto& item : index) {
            if (token.stop_requested()) return cancelled();
            names.push_back(item.first);
          }
          return geometry::picture_3mf(open,names,bounds,token);
        });
    if (!result) {
      if (result.error().message_id == "am.model.invalid_3mf") return image::Reduced{{},"decode_failed"};
      if (result.error().ctx.operation == "model.limit") return image::Reduced{{},"too_large"};
    }
    return result;
  }
#endif
  return image::project_picture(file.type,[&](std::span<std::uint8_t> block) {
    return stream.read(std::as_writable_bytes(block));
  },bounds,stop);
}
}  // namespace

// Shared by short-lived inspector sessions and the card worker of one window.
// Never hold the lock during file I/O, decoding or callbacks.
class ProjectCache {
 public:
  std::mutex mutex;
  std::list<std::pair<std::string,Bytes>> pictures;
  std::uint64_t used = 0;
  std::map<std::string,std::string> refusals;

  Bytes get(const std::string& key) {
    std::lock_guard lock(mutex);
    auto it = std::find_if(pictures.begin(),pictures.end(),[&](const auto& p) { return p.first == key; });
    if (it == pictures.end()) return {};
    pictures.splice(pictures.begin(),pictures,it);
    return pictures.front().second;
  }
  void store(const std::string& key, const Bytes& bytes, std::uint64_t limit) {
    if (bytes.size() > limit) return;
    std::lock_guard lock(mutex);
    while (used > limit-bytes.size()) {
      used -= pictures.back().second.size();
      pictures.pop_back();
    }
    pictures.emplace_front(key,bytes);
    used += bytes.size();
  }
};
std::shared_ptr<ProjectCache> make_project_cache() { return std::make_shared<ProjectCache>(); }

Result<Thumbnail> CatalogSession::project_picture(const repository::AssetRef& ref, std::string_view selected,
    std::string_view manifest, int edge, ProjectCache& cache, std::stop_token stop) {
  try {
    check(stop);
    if (edge != 256 && edge != 512)
      return Error::make(Errc::invalid_argument,"Invalid edge").id("am.query.invalid_value");
    if (ref.library_id != library_id()) return changed();
    auto current = take(reader_.preview_sources(ref.asset_id,{stop,{}},catalog::query::PreviewSelection::manifest_only));
    if (manifest != current.manifest_sha256) return changed();
    auto snap = take(library_.assets().snapshot(ref,true));
    if (snap.base().manifest_sha256 != manifest) return changed();
    const auto projects = take(detail::project_files(snap.manifest(),stop));
    std::unordered_map<std::string_view,const asset_zip::EntryInfo*> entries;
    for (const auto& entry : snap.archive().entries()) {
      check(stop);
      entries.emplace(entry.raw_name,&entry);
    }
    const bool card = selected.empty();
    std::map<std::pair<std::uint64_t,std::string_view>,Candidate> choices;
    for (const auto& item : snap.manifest().known().at("files")) {
      check(stop);
      const auto& id = item.at("id").get_ref<const std::string&>();
      if (!card && id != selected) continue;
      auto it = projects.find(id);
      if (it == projects.end()) continue;
      const auto& path = item.at("storage_path").get_ref<const std::string&>();
      auto pos = entries.find(path);
      if (pos == entries.end()) return damaged();
      const auto& sha = item.at("sha256").get_ref<const std::string&>();
      const auto& entry = *pos->second;
      choices.emplace(std::make_pair(UINT64_MAX-entry.uncompressed_size,std::string_view(path)),
                      Candidate{id,sha,entry,it->second});
      if (choices.size() > P::projects) choices.erase(std::prev(choices.end()));
    }
    if (!card && choices.empty()) return changed();
    asset_zip::ReadBudget budget(card ? P::automatic : P::manual);
    Thumbnail missing;
    missing.reason = "no_image";
    for (const auto& choice : choices) {
      check(stop);
      const auto& file = choice.second;
      const auto limit = file.type == Project::three_mf ? (card ? P::card_package : P::package)
                                                         : (card ? P::automatic : P::manual);
      if (file.entry.uncompressed_size > limit) {
        missing.reason = "too_large";
        continue;
      }
      Thumbnail out;
      out.file_id = file.id;
      Thumbnail small;
      if (edge == 256) {
        small.file_id = file.id;
        small.key = picture_key(file.type,file.sha,edge);
        if (load_cached(small,edge,stop)) return small;
      }
      out.key = picture_key(file.type,file.sha,512);
      const auto key = ref.library_id+"/"+out.key;
      const auto refusal = key+"/"+file.id+"/"+std::to_string(options_.limits.max_bytes)+"/"+
                           std::to_string(options_.limits.max_pixels);
      auto bytes = cache.get(key);
      const bool fromMemory = !bytes.empty();
      if (fromMemory) {
        out.pixels = take(image::read_thumbnail(bytes,512));
        out.webp = std::move(bytes);
        out.cache_hit = true;
      } else if (!load_cached(out,512,stop)) {
        {
          std::lock_guard lock(cache.mutex);
          auto it = cache.refusals.find(refusal);
          if (it != cache.refusals.end()) {
            missing.reason = it->second;
            missing.cache_hit = true;
            continue;
          }
        }
        if (file.entry.uncompressed_size > budget.remaining()) continue;
        auto stream = take(snap.archive().open_entry(file.entry.index,budget,true));
        auto picture = take(extract(stream,file,options_.limits,stop));
        check(stop);
        const auto verified = stream.verification();
        if (!verified || !verified->sha256 || verified->size != file.entry.uncompressed_size ||
            detail::hex(*verified->sha256) != file.sha) return damaged();
        if (!picture.reason.empty()) {
          missing.reason = picture.reason;
          std::lock_guard lock(cache.mutex);
          cache.refusals.emplace(refusal,picture.reason);
          continue;
        }
        encode_and_cache(out,picture.pixels,512,stop);
      }
      check(stop);
      if (!options_.disk_cache && !fromMemory) cache.store(key,out.webp,options_.memory_bytes);
      if (edge == 512) return out;
      auto reduced = take(image::fit_picture(out.pixels,edge,stop));
      encode_and_cache(small,reduced,edge,stop);
      return small;
    }
    return missing;
  } catch (const Error& error) {
    return error;
  } catch (const std::bad_alloc&) {
    return Error::make(Errc::resource_exhausted,"Project allocation failed").id("am.catalog.out_of_memory");
  } catch (...) {
    return Error::make(Errc::internal,"Picture read failed").id("am.catalog.error");
  }
}
}  // namespace am::application
