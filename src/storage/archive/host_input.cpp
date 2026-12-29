#include "am/storage/archive/host_input.hpp"
#include "am/storage/asset_zip/sha256.hpp"
#include "am/storage/asset_zip/sink.hpp"
#include "am/foundation/paths.hpp"
#include "am/foundation/unicode.hpp"
#include "am/foundation/uuid.hpp"
#include <algorithm>
#include <array>
#include <limits>
#include <set>
#include <zlib.h>

namespace am::archive {
namespace {
Error fail(Errc code,std::string id) {
  return Error::make(code,"Input archive operation failed").in("storage.archive").id(std::move(id));
}
template<class T> T take(Result<T> value) {if(!value) throw value.error();return std::move(*value);}
void take(Result<void> value) {if(!value) throw value.error();}
template<class T,class F> Result<T> guarded(F&& body) {
  try {return body();}
  catch(const Error& e) {return e;}
  catch(const std::bad_alloc&) {return fail(Errc::resource_exhausted,"am.archive.out_of_memory");}
  catch(const std::filesystem::filesystem_error& e) {
    return e.code()==std::errc::no_space_on_device ? fail(Errc::insufficient_space,"am.import.archive.insufficient_space")
                                                 : fail(Errc::io_error,"am.archive.io_error");
  }
  catch(...) {return fail(Errc::io_error,"am.archive.io_error");}
}
std::string hex(const asset_zip::Sha256Digest& bytes) {
  constexpr char alphabet[]="0123456789abcdef";std::string out;
  for(auto b:bytes) {const auto n=std::to_integer<unsigned>(b);out+=alphabet[n>>4];out+=alphabet[n&15];}
  return out;
}
struct RarName {std::string bytes;bool unicode=false;};
std::vector<RarName> rar_names(const std::vector<std::filesystem::path>& paths,const HostArchive& archive,
    const std::shared_ptr<ZipInputJob>& job,std::stop_token stop) {
  std::vector<RarName> names;
  std::uint64_t directory_bytes=0;
  for(const auto& volume:archive.volumes) {
    if(!volume.used) continue;
    const auto& path=paths.at(volume.index);
    take(job->observe_archive_open(path));
    auto source=take(asset_zip::import_source(path));
    const auto read=[&](std::uint64_t offset,std::size_t count) {
      take(job->check_archive(path,stop));
      if(count>job->limits().zip.max_directory_bytes-directory_bytes) take(job->exceed("max_directory_bytes"));
      if(offset>source->size() || count>source->size()-offset) throw fail(Errc::corrupt_data,"am.archive.corrupt");
      directory_bytes+=count;
      std::vector<std::byte> bytes(count);std::size_t done=0;
      while(done<count) {const auto n=take(source->read_at(offset+done,std::span(bytes).subspan(done)));if(!n) throw fail(Errc::corrupt_data,"am.archive.corrupt");done+=n;}
      return bytes;
    };
    const auto little=[](std::span<const std::byte> b,std::size_t at,unsigned width) {
      std::uint64_t n=0;for(unsigned i=0;i<width;++i)n|=std::uint64_t(std::to_integer<unsigned>(b[at+i]))<<(8*i);return n;
    };
    const auto signature=read(0,7);
    constexpr std::array<unsigned char,7> magic{'R','a','r','!',0x1a,7,0};
    if(!std::equal(signature.begin(),signature.end(),magic.begin(),[](auto a,auto b){return std::to_integer<unsigned>(a)==b;}))
      throw fail(Errc::corrupt_data,"am.archive.corrupt");
    std::uint64_t offset=7;
    while(offset<source->size()) {
      auto header=read(offset,7);
      const auto type=little(header,2,1),flags=little(header,3,2),size=little(header,5,2);
      if(size<7) throw fail(Errc::corrupt_data,"am.archive.corrupt");
      const auto rest=read(offset+7,static_cast<std::size_t>(size-7));header.insert(header.end(),rest.begin(),rest.end());
      const auto crc=static_cast<std::uint32_t>(::crc32(0,reinterpret_cast<const Bytef*>(header.data()+2),static_cast<uInt>(header.size()-2)));
      if((crc&65535)!=little(header,0,2)) throw fail(Errc::corrupt_data,"am.archive.corrupt");
      if(type==0x7b) break;
      std::uint64_t packed=0;
      if(flags&0x8000) {if(size<11) throw fail(Errc::corrupt_data,"am.archive.corrupt");packed=little(header,7,4);}
      if(type==0x74) {
        if(size<32 || ((flags&0x100) && size<40)) throw fail(Errc::corrupt_data,"am.archive.corrupt");
        packed=little(header,7,4);
        const auto begin=(flags&0x100)?40U:32U;
        if(flags&0x100) packed|=little(header,32,4)<<32;
        const auto length=little(header,26,2);
        if(begin+length>size) throw fail(Errc::corrupt_data,"am.archive.corrupt");
        // Continuations belong to the first part's SDK record, not a new entry.
        if(!(flags&1)) names.push_back({std::string(reinterpret_cast<const char*>(header.data()+begin),static_cast<std::size_t>(length)),(flags&0x200)!=0});
      }
      if(size>source->size()-offset || packed>source->size()-offset-size) throw fail(Errc::corrupt_data,"am.archive.corrupt");
      offset+=size+packed;
    }
  }
  return names;
}
}
struct ArchiveTempFile::Impl {
  std::filesystem::path path;
  std::shared_ptr<ZipInputJob> job;
  std::shared_ptr<asset_zip::RandomAccessSink> sink;
  asset_zip::Sha256 hash;
  std::uint64_t bytes=0,reserved=0;
  std::string digest;
  Impl(std::filesystem::path p,std::shared_ptr<ZipInputJob> j,std::shared_ptr<asset_zip::RandomAccessSink> s,asset_zip::Sha256 h)
    :path(std::move(p)),job(std::move(j)),sink(std::move(s)),hash(std::move(h)) {}
};
ArchiveTempFile::ArchiveTempFile(std::unique_ptr<Impl> p):impl_(std::move(p)) {}
ArchiveTempFile::~ArchiveTempFile() {
  impl_->sink.reset();
  std::error_code ignored;std::filesystem::remove(paths::native(impl_->path),ignored);std::filesystem::remove(paths::native(impl_->path.parent_path()),ignored);
  impl_->job->release_temporary(impl_->reserved);
}
Result<std::shared_ptr<ArchiveTempFile>> ArchiveTempFile::create(const std::filesystem::path& directory,
    std::uint32_t index,std::shared_ptr<ZipInputJob> job) {
  return guarded<std::shared_ptr<ArchiveTempFile>>([&] {
    if(directory.empty() || !job) throw fail(Errc::invalid_argument,"am.archive.temp_unavailable");
    auto hash=take(asset_zip::Sha256::create());
    const auto parent=directory/Uuid::v4().to_string();std::filesystem::create_directories(paths::native(parent));
    const auto path=parent/(std::to_string(index)+".bin");
    struct Pending {
      std::filesystem::path path;bool active=true;
      ~Pending() {if(active) {std::error_code ignored;std::filesystem::remove(paths::native(path),ignored);std::filesystem::remove(paths::native(path.parent_path()),ignored);}}
    } pending{path};
    auto sink=take(asset_zip::file_sink(path));
    auto result=std::shared_ptr<ArchiveTempFile>(new ArchiveTempFile(std::make_unique<Impl>(path,std::move(job),std::move(sink),std::move(hash))));
    pending.active=false;return result;
  });
}
Result<void> ArchiveTempFile::write(std::span<const std::byte> bytes) {
  return guarded<void>([&]() -> Result<void> {
    take(impl_->job->reserve_temporary(bytes.size()));impl_->reserved+=bytes.size();
    take(impl_->sink->write_at(impl_->bytes,bytes));take(impl_->hash.update(bytes));impl_->bytes+=bytes.size();return {};
  });
}
Result<void> ArchiveTempFile::finish() {
  return guarded<void>([&]() -> Result<void> {
    take(impl_->sink->flush());take(impl_->sink->close());impl_->digest=hex(take(impl_->hash.finish()));return {};
  });
}
const std::filesystem::path& ArchiveTempFile::path() const noexcept {return impl_->path;}
std::uint64_t ArchiveTempFile::size() const noexcept {return impl_->bytes;}
const std::string& ArchiveTempFile::sha256() const noexcept {return impl_->digest;}
Result<std::string> hash_archive_file(const std::filesystem::path& path,std::stop_token stop,std::function<Result<void>()> check) {
  return guarded<std::string>([&] {
    auto source=take(asset_zip::import_source(path));auto hash=take(asset_zip::Sha256::create());
    std::array<std::byte,65536> buffer{};std::uint64_t offset=0;
    while(offset<source->size()) {
      if(stop.stop_requested()) throw fail(Errc::cancelled,"am.archive.cancelled");
      if(check) take(check());
      const auto n=take(source->read_at(offset,buffer));if(!n) throw fail(Errc::io_error,"am.archive.io_error");
      take(hash.update(std::span(buffer).first(n)));offset+=n;
    }
    return hex(take(hash.finish()));
  });
}
struct HostInput::Impl {
  ArchiveHostClient client;
  std::shared_ptr<ZipInputJob> job;
  std::vector<std::filesystem::path> paths;
  std::vector<HostInputEntry> entries;
  Impl(ArchiveHostClient c,std::shared_ptr<ZipInputJob> j,std::vector<std::filesystem::path> p)
    :client(std::move(c)),job(std::move(j)),paths(std::move(p)) {}
};
HostInput::HostInput(std::unique_ptr<Impl> p):impl_(std::move(p)) {}
HostInput::HostInput(HostInput&&) noexcept=default;
HostInput& HostInput::operator=(HostInput&&) noexcept=default;
HostInput::~HostInput()=default;
const HostArchive& HostInput::summary() const noexcept {return impl_->client.archive();}
std::span<const HostInputEntry> HostInput::entries() const noexcept {return impl_->entries;}
const std::vector<std::filesystem::path>& HostInput::volumes() const noexcept {return impl_->paths;}
Result<HostInput> HostInput::open(std::vector<std::filesystem::path> paths,std::shared_ptr<ZipInputJob> job,HostOptions options,std::stop_token stop) {
  return guarded<HostInput>([&] {
    if(!job || paths.empty()) throw fail(Errc::invalid_argument,"am.archive.invalid_job");
    for(const auto& path:paths) take(job->observe_archive_open(path));
    const auto& limits=job->limits();
    // One policy snapshot for both backends; HostOptions supplies process configuration.
    options.limits.max_entries=limits.zip.max_entries;
    options.limits.max_name_bytes=limits.zip.max_name_bytes;
    options.limits.max_directory_bytes=limits.zip.max_directory_bytes;
    options.limits.max_entry_bytes=limits.zip.max_entry_bytes;
    options.limits.max_unpacked_bytes=std::max<std::uint64_t>(1,job->remaining());
    options.limits.max_ratio=limits.max_ratio;
    const auto milliseconds=std::chrono::duration<long double,std::milli>(limits.max_seconds_per_container).count();
    options.limits.max_seconds_per_container=milliseconds>=static_cast<long double>(std::chrono::milliseconds::max().count())?
      std::chrono::milliseconds::max():std::chrono::milliseconds(static_cast<std::chrono::milliseconds::rep>(milliseconds));
    auto client=take(ArchiveHostClient::start(options,stop));
    auto opened=client.open(paths,stop);
    if(!opened) {
      if(opened.error().message_id=="am.import.limit_exceeded" && !opened.error().ctx.detail.empty()) take(job->exceed(opened.error().ctx.detail));
      throw opened.error();
    }
    auto out=std::make_unique<Impl>(std::move(client),job,std::move(paths));
    std::vector<RarName> names;
    if(opened->format=="rar4") {names=rar_names(out->paths,*opened,job,stop);if(names.size()!=opened->entries.size()) throw fail(Errc::unsupported,"am.archive.entry_unsupported");}
    std::set<std::string> exact,folded;
    for(const auto& item:opened->entries) {
      HostInputEntry e;e.info=item;e.path=item.path;std::replace(e.path.begin(),e.path.end(),'\\','/');
      if(!item.size) throw fail(Errc::unsupported,"am.archive.entry_unsupported");
      e.name_encoding=opened->format=="rar5"?"utf-8(rar5)":opened->format=="7z"?"utf-16le(7z)":names[item.index].unicode?"unicode(rar4)":"rar4(engine-default)";
      if(opened->format=="rar4" && !names[item.index].unicode) {e.raw_path=names[item.index].bytes;e.encoding_exact=false;}
      auto key=e.path;if(item.is_dir && key.ends_with('/')) key.pop_back();
      if(item.path_invalid) e.path_problem="name_invalid_unicode";
      else if(!am::paths::check_container_path(key,am::paths::ContainerPathProfile::plain)) e.path_problem="unsafe_entry_path";
      if(!exact.insert(e.path).second) e.path_problem="duplicate_entry_name";
      else if(!folded.insert(unicode::path_collision_key(key)).second) e.path_problem="case_collision";
      out->entries.push_back(std::move(e));
    }
    return HostInput(std::move(out));
  });
}
Result<HostExtractReport> HostInput::extract(std::vector<std::uint32_t> indices,ArchiveHostClient::Sink sink,std::stop_token stop) {
  return guarded<HostExtractReport>([&] {
    take(impl_->job->check_archive(impl_->paths.front(),stop));
    auto result=impl_->client.extract(std::move(indices),[&](auto index,auto bytes) -> Result<void> {
      auto charged=impl_->job->charge_archive(impl_->paths.front(),index,bytes.size(),stop);if(!charged) return charged;
      return sink(index,bytes);
    },stop);
    if(!result) {
      if(result.error().message_id=="am.import.limit_exceeded" && !result.error().ctx.detail.empty()) take(impl_->job->exceed(result.error().ctx.detail));
      throw result.error();
    }
    take(impl_->job->check_archive(impl_->paths.front(),stop));return std::move(*result);
  });
}
Result<std::map<std::uint32_t,std::vector<std::byte>>> HostInput::samples(std::vector<std::uint32_t> indices,std::size_t count,std::stop_token stop) {
  return guarded<std::map<std::uint32_t,std::vector<std::byte>>>([&] {
    std::map<std::uint32_t,std::vector<std::byte>> bytes;
    if(indices.empty()) return bytes;
    for(auto index:indices) bytes[index];
    auto result=take(extract(std::move(indices),[&](auto index,auto chunk) -> Result<void> {
      auto& sample=bytes.at(index);const auto n=std::min(count-sample.size(),chunk.size());sample.insert(sample.end(),chunk.begin(),chunk.begin()+static_cast<std::ptrdiff_t>(n));return {};
    },stop));
    for(const auto& item:result.entries) if(item.problem) {impl_->entries.at(item.index).problem=item.problem;bytes.erase(item.index);}
    return bytes;
  });
}
Result<std::map<std::size_t,std::string>> HostInput::volume_hashes(std::stop_token stop) const {
  return guarded<std::map<std::size_t,std::string>>([&] {
    std::map<std::size_t,std::string> out;
    for(const auto& volume:summary().volumes) if(volume.used) {
      take(impl_->job->observe_archive_open(impl_->paths.at(volume.index)));
      out.emplace(volume.index,take(hash_archive_file(impl_->paths.at(volume.index),stop,[&]{return impl_->job->check_archive(impl_->paths.front(),stop);})));
    }
    return out;
  });
}
namespace {
void preflight_space(const std::filesystem::path& path,std::uint64_t bytes,
    const std::shared_ptr<ZipInputJob>& job,const ArchiveSpace& hook) {
  if(path.empty()) throw fail(Errc::unsupported,"am.archive.temp_unavailable");
  if(bytes>job->temporary_remaining()) take(job->exceed("max_temp_bytes"));
  std::filesystem::create_directories(paths::native(path));
  const auto free=hook?take(hook(path)):std::filesystem::space(paths::native(path)).available;
  if(bytes>free) throw fail(Errc::insufficient_space,"am.import.archive.insufficient_space");
}
}
Result<ArchiveFiles> materialize_host_entries(HostInput& input,std::vector<std::uint32_t> indices,
    const std::filesystem::path& directory,std::shared_ptr<ZipInputJob> job,ArchiveSpace space,std::stop_token stop) {
  return guarded<ArchiveFiles>([&] {
    ArchiveFiles out;if(indices.empty()) return out;
    std::sort(indices.begin(),indices.end());indices.erase(std::unique(indices.begin(),indices.end()),indices.end());
    std::uint64_t total=0;
    for(const auto index:indices) {
      if(index>=input.entries().size()) throw fail(Errc::invalid_argument,"am.archive.entry_unsupported");
      const auto size=input.entries()[index].info.size.value_or(0);
      if(size>UINT64_MAX-total) take(job->exceed("max_temp_bytes"));
      total+=size;
    }
    preflight_space(directory,total,job,space);
    out.report=take(input.extract(indices,[&](auto index,auto bytes) -> Result<void> {
      return guarded<void>([&]() -> Result<void> {
        if(!out.files.contains(index)) out.files[index]=take(ArchiveTempFile::create(directory,index,job));
        return out.files.at(index)->write(bytes);
      });
    },stop));
    for(auto& result:out.report.entries) {
      if(result.problem) {out.files.erase(result.index);continue;}
      if(!out.files.contains(result.index)) out.files[result.index]=take(ArchiveTempFile::create(directory,result.index,job));
      auto& file=out.files.at(result.index);
      if(file->size()!=input.entries()[result.index].info.size) {
        result.result="unexpected_end";result.problem=fail(Errc::corrupt_data,"am.archive.entry_truncated");out.files.erase(result.index);continue;
      }
      take(file->finish());
    }
    return out;
  });
}
Result<std::shared_ptr<ArchiveTempFile>> materialize_zip_entry(const ZipInput& input,std::uint32_t index,
    const std::filesystem::path& directory,std::shared_ptr<ZipInputJob> job,std::stop_token stop) {
  return guarded<std::shared_ptr<ArchiveTempFile>>([&] {
    if(index>=input.entries().size()) throw fail(Errc::invalid_argument,"am.archive.entry_unsupported");
    preflight_space(directory,input.entries()[index].info.uncompressed_size,job,{});
    auto file=take(ArchiveTempFile::create(directory,index,job));auto stream=take(input.open_entry(index,true));
    std::array<std::byte,65536> bytes{};
    for(;;) {
      take(job->check_archive(input.label(),stop));
      const auto n=take(stream.read(bytes));if(!n)break;take(file->write(std::span(bytes).first(n)));
    }
    if(!stream.verification()) throw fail(Errc::corrupt_data,"am.archive.entry_corrupt");
    take(file->finish());return file;
  });
}
} // namespace am::archive
