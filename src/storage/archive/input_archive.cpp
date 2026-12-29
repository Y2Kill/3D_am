#include "am/storage/archive/input_archive.hpp"
#include "am/foundation/signature.hpp"
#include "am/foundation/unicode.hpp"
#include <algorithm>
#include <array>

namespace am::archive {
namespace {
Error failure(Errc c,std::string id) {return Error::make(c,"Input archive operation failed").in("storage.archive").id(std::move(id));}
template<class T> T take(Result<T> r) {if(!r)throw r.error();return std::move(*r);}
void take(Result<void> r) {if(!r)throw r.error();}
template<class T,class F> Result<T> guard(F&& f) {
  try {return f();} catch(const Error& e){return e;}
  catch(const std::bad_alloc&){return failure(Errc::resource_exhausted,"am.archive.out_of_memory");}
  catch(...){return failure(Errc::io_error,"am.archive.io_error");}
}
std::string format(const std::filesystem::path& path) {
  auto source=take(asset_zip::import_source(path));std::array<std::byte,16> bytes{};
  const auto n=take(source->read_at(0,bytes));
  const auto kind=to_string(detect_kind(std::span(reinterpret_cast<const std::uint8_t*>(bytes.data()),n),source->size()));
  if(kind=="archive.zip")return "zip";
  if(kind=="archive.rar4")return "rar4";
  if(kind=="archive.rar5")return "rar5";
  if(kind=="archive.7z")return "7z";
  throw failure(Errc::unsupported,"am.archive.format_unsupported");
}
bool check_set(const InputArchiveEntry& e) {
  auto name=unicode::path_collision_key(e.path);const auto slash=name.find_last_of('/');
  const auto leaf=name.substr(slash==std::string::npos?0:slash+1);
  return leaf.starts_with("._") || name.starts_with("__macosx/") || name.ends_with(".zip") ||
    name.ends_with(".rar") || name.ends_with(".7z") || name.ends_with(".3mf") ||
    (leaf.size()>=4 && leaf[leaf.size()-4]=='.' &&
      ((leaf[leaf.size()-3]=='r' && std::all_of(leaf.end()-2,leaf.end(),[](char c){return c>='0'&&c<='9';})) ||
       std::all_of(leaf.end()-3,leaf.end(),[](char c){return c>='0'&&c<='9';})));
}
}
struct InputArchive::Impl {
  // Retain numeric files until all backend handles are closed.
  std::shared_ptr<ArchiveTempFile> backing;
  std::map<std::uint32_t,std::shared_ptr<ArchiveTempFile>> files;
  std::optional<ZipInput> zip;
  std::optional<HostInput> host;
  std::optional<HostArchive> narrowed;
  std::shared_ptr<ZipInputJob> job;
  HostOptions options;
  std::vector<InputArchiveEntry> entries;
  std::map<std::uint32_t,std::vector<std::byte>> samples;
  std::string container;
  mutable std::optional<std::string> digest;
  std::filesystem::path path,label;
  std::uint64_t depth=1;
  bool temporary=false;
  asset_zip::ArchiveSummary empty_summary;
  void copy_entries() {
    entries.clear();
    if(zip) for(const auto& item:zip->entries()) {InputArchiveEntry e;static_cast<ZipInputEntry&>(e)=item;entries.push_back(std::move(e));}
    else for(const auto& item:host->entries()) {
      InputArchiveEntry e;e.path=item.path;e.name_encoding=item.name_encoding;e.encoding_exact=item.encoding_exact;
      e.path_problem=item.path_problem;if(item.info.path_invalid)e.problem_code="name_invalid_unicode";e.read_problem=item.problem;e.method_name=item.info.method_name;
      e.info.index=item.info.index;e.info.raw_name=item.raw_path;e.info.uncompressed_size=*item.info.size;
      e.info.compressed_size=item.info.packed.value_or(0);e.compressed_size_known=item.info.packed.has_value();
      e.info.crc32=item.info.crc32.value_or(0);e.crc32_known=item.info.crc32.has_value();e.info.encrypted=item.info.encrypted;
      e.info.kind=item.info.is_special?asset_zip::EntryKind::special:item.info.is_link?asset_zip::EntryKind::symlink:item.info.is_dir?asset_zip::EntryKind::directory:asset_zip::EntryKind::regular;
      entries.push_back(std::move(e));
    }
  }
};
InputArchive::InputArchive(std::shared_ptr<Impl> p):impl_(std::move(p)) {}
Result<InputArchive> InputArchive::open(std::vector<std::filesystem::path> paths,std::shared_ptr<ZipInputJob> job,HostOptions options,std::stop_token stop) {
  return guard<InputArchive>([&] {
    if(paths.empty() || !job)throw failure(Errc::invalid_argument,"am.archive.invalid_job");
    take(job->check_archive(paths.front(),stop));
    auto p=std::make_shared<Impl>();p->job=std::move(job);p->options=std::move(options);p->path=p->label=paths.front();p->container=format(paths.front());
    if(p->container=="zip") {
      if(paths.size()!=1)throw failure(Errc::unsupported,"am.archive.format_unsupported");
      p->zip=take(ZipInput::open(paths.front(),p->job));
    } else {p->host=take(HostInput::open(std::move(paths),p->job,p->options,stop));p->container=p->host->summary().format;}
    p->copy_entries();return InputArchive(std::move(p));
  });
}
const std::vector<InputArchiveEntry>& InputArchive::entries() const noexcept{return impl_->entries;}
const std::string& InputArchive::container() const noexcept{return impl_->container;}
bool InputArchive::host() const noexcept{return impl_->host.has_value();}
const asset_zip::ArchiveSummary& InputArchive::summary() const noexcept{return impl_->zip?impl_->zip->summary():impl_->empty_summary;}
const HostArchive* InputArchive::host_summary() const noexcept{return impl_->narrowed?&*impl_->narrowed:impl_->host?&impl_->host->summary():nullptr;}
Result<void> InputArchive::narrow_to_used(std::size_t n) {
  return guard<void>([&]() -> Result<void> {
    const auto* summary=host_summary();
    if(!summary || n==0 || n!=summary->used_volumes || n>summary->volumes.size())
      throw failure(Errc::internal,"am.internal");
    // The host opens only the used 7z prefix; RAR callbacks open only requested
    // volumes. Unused paths have no retained source descriptor in either backend.
    auto narrowed=*summary;
    narrowed.volumes.resize(n);
    narrowed.unused_volumes=0;
    impl_->narrowed=std::move(narrowed);
    return {};
  });
}
const std::filesystem::path& InputArchive::label() const noexcept{return impl_->label;}
const std::filesystem::path& InputArchive::physical_path() const noexcept{return impl_->path;}
bool InputArchive::temporary() const noexcept{return impl_->temporary || (impl_->zip && impl_->zip->temporary());}
std::uint64_t InputArchive::size() const noexcept {
  if(impl_->zip)return impl_->zip->size();
  std::uint64_t n=0;for(const auto& v:impl_->host->summary().volumes)if(v.used)n+=v.size.value_or(0);return n;
}
bool InputArchive::multiple() const noexcept {return impl_->narrowed?impl_->narrowed->volumes.size()>1:impl_->host && impl_->host->volumes().size()>1;}
std::vector<ZipInputIdentity> InputArchive::identity() const {
  std::vector<ZipInputIdentity> out;for(const auto& e:entries())out.push_back({e.info.raw_name,e.path,e.name_encoding,e.info.uncompressed_size,e.info.compressed_size,e.info.crc32,e.info.method,e.info.kind,e.info.encrypted});return out;
}
Result<std::string> InputArchive::sha256(std::stop_token stop) const {
  return guard<std::string>([&] {
    if(multiple())throw failure(Errc::unsupported,"am.archive.multivolume_digest_unavailable");
    if(!impl_->digest) {
      if(impl_->backing && impl_->path==impl_->backing->path())impl_->digest=impl_->backing->sha256();
      else {
        take(impl_->job->observe_archive_hash(impl_->label));
        impl_->digest=impl_->zip?take(impl_->zip->sha256(stop)):take(hash_archive_file(impl_->path,stop,[&]{return impl_->job->check_archive(impl_->label,stop);}));
      }
    }
    return *impl_->digest;
  });
}
Result<std::map<std::size_t,std::string>> InputArchive::volume_hashes(std::stop_token stop) const {
  if(impl_->host)return impl_->host->volume_hashes(stop);
  return guard<std::map<std::size_t,std::string>>([&]{return std::map<std::size_t,std::string>{{0,take(sha256(stop))}};});
}
Result<void> InputArchive::prepare_samples(std::stop_token stop) {
  return guard<void>([&]() -> Result<void> {
    if(!impl_->host)return {};
    std::vector<std::uint32_t> selected;
    for(const auto& e:entries())if(e.info.kind==asset_zip::EntryKind::regular && !e.info.encrypted && check_set(e))selected.push_back(static_cast<std::uint32_t>(e.info.index));
    impl_->samples=take(impl_->host->samples(std::move(selected),kSignatureProbeBytes,stop));impl_->copy_entries();return {};
  });
}
Result<std::vector<std::byte>> InputArchive::sample(std::size_t index,std::size_t n) const {
  if(impl_->zip)return impl_->zip->sample(index,n);
  return guard<std::vector<std::byte>>([&] {
    const auto& e=entries().at(index);if(e.read_problem)throw *e.read_problem;
    const auto at=impl_->samples.find(static_cast<std::uint32_t>(index));
    if(at==impl_->samples.end())return std::vector<std::byte>{};
    auto out=at->second;if(out.size()>n)out.resize(n);return out;
  });
}
Result<ArchiveFiles> InputArchive::materialize(std::vector<std::uint32_t> indices,const std::filesystem::path& directory,ArchiveSpace space,std::stop_token stop) {
  if(!impl_->host)return failure(Errc::invalid_argument,"am.archive.entry_unsupported");
  return guard<ArchiveFiles>([&] {auto out=take(materialize_host_entries(*impl_->host,std::move(indices),directory,impl_->job,std::move(space),stop));impl_->files=out.files;return out;});
}
Result<ZipInputStream> InputArchive::open_entry(std::size_t index,bool sha256) const {
  if(!impl_->zip || index>=entries().size() || entries()[index].info.kind!=asset_zip::EntryKind::regular)
    return failure(Errc::invalid_argument,"am.archive.entry_unsupported");
  return impl_->zip->open_entry(index,sha256);
}
Result<HostExtractReport> InputArchive::read_entries(std::vector<std::uint32_t> indices, ArchiveHostClient::Sink sink,
                                                     std::stop_token stop) {
  if (impl_->host) return impl_->host->extract(std::move(indices), std::move(sink), stop);
  return guard<HostExtractReport>([&] {
    HostExtractReport report;
    std::sort(indices.begin(), indices.end());
    indices.erase(std::unique(indices.begin(), indices.end()), indices.end());
    for (const auto index : indices) {
      HostEntryResult result;
      result.index = index;
      result.result = "ok";
      try {
        take(impl_->job->check_archive(impl_->label, stop));
        auto stream = take(open_entry(index));
        std::array<std::byte, 65536> bytes{};
        for (;;) {
          take(impl_->job->check_archive(impl_->label, stop));
          const auto n = take(stream.read(bytes));
          if (!n) break;
          take(sink(index, std::span(bytes).first(n)));
          result.bytes += n;
        }
        if (!stream.verification()) throw failure(Errc::corrupt_data, "am.archive.entry_corrupt");
      } catch (const Error& e) {
        if (e.code == Errc::cancelled) throw;
        result.result = "failed";
        result.problem = e;
      }
      report.entries.push_back(std::move(result));
    }
    return report;
  });
}
std::shared_ptr<ArchiveTempFile> InputArchive::temporary_file(std::size_t index) const {
  const auto at=impl_->files.find(static_cast<std::uint32_t>(index));return at==impl_->files.end()?nullptr:at->second;
}
Result<InputArchive> InputArchive::open_nested(std::size_t index,const std::filesystem::path& directory,std::stop_token stop,std::string_view expected_container) const {
  return guard<InputArchive>([&] {
    if(index>=entries().size())throw failure(Errc::invalid_argument,"am.archive.entry_unsupported");
    if(impl_->depth>=impl_->job->limits().max_depth)take(impl_->job->exceed("max_depth"));
    auto logical=impl_->label;logical+=std::filesystem::path("!"+std::to_string(index));
    take(impl_->job->check_archive(logical,stop));
    // Stored and compressed ZIP-in-ZIP retain the established reader and snapshot path.
    if(impl_->zip && expected_container=="zip") {
      auto p=std::make_shared<Impl>();p->job=impl_->job;p->options=impl_->options;p->container="zip";
      p->zip=take(impl_->zip->open_nested(index,directory,stop));p->path=p->zip->label();p->label=p->path;
      p->depth=impl_->depth+1;p->temporary=p->zip->temporary();p->backing=impl_->backing;
      take(p->job->bind_archive_label(p->label,logical));p->label=logical;p->copy_entries();return InputArchive(std::move(p));
    }
    if(directory.empty())throw failure(Errc::unsupported,"am.archive.temp_unavailable");
    auto file=temporary_file(index);
    if(!file) {
      if(impl_->zip)file=take(materialize_zip_entry(*impl_->zip,static_cast<std::uint32_t>(index),directory,impl_->job,stop));
      else {
        auto materialized=take(materialize_host_entries(*impl_->host,{static_cast<std::uint32_t>(index)},directory,impl_->job,{},stop));
        if(!materialized.report.success())throw materialized.report.entries.front().problem.value_or(failure(Errc::corrupt_data,"am.archive.entry_corrupt"));
        file=materialized.files.at(static_cast<std::uint32_t>(index));
      }
    }
    take(impl_->job->bind_archive_label(file->path(),logical));
    auto result=take(open({file->path()},impl_->job,impl_->options,stop));result.impl_->backing=std::move(file);
    result.impl_->depth=impl_->depth+1;result.impl_->temporary=true;
    result.impl_->label=logical;return result;
  });
}
} // namespace am::archive
