#include "am/storage/archive/zip_input.hpp"
#include "am/foundation/text_encoding.hpp"
#include "am/foundation/unicode.hpp"
#include "am/foundation/uuid.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <fstream>
#include <map>
#include <mutex>
#include <zlib.h>

namespace am::archive {
namespace {
Error failure(Errc code, std::string id, std::string detail = {}) {
  return Error::make(code,"ZIP input operation failed",std::move(detail)).in("storage.archive").id(std::move(id));
}
template<class T> T take(Result<T> r) { if(!r) throw r.error(); return std::move(*r); }
void take(Result<void> r) { if(!r) throw r.error(); }
template<class T,class F> Result<T> checked(F&& f) {
  try { return f(); }
  catch(const Error& e) { return e; }
  catch(const std::bad_alloc&) { return failure(Errc::resource_exhausted,"am.archive.out_of_memory"); }
  catch(const std::exception& e) { return failure(Errc::io_error,"am.archive.io_error",e.what()); }
  catch(...) { return failure(Errc::internal,"am.archive.internal_error"); }
}
std::uint32_t little(std::span<const std::byte> b,std::size_t p,unsigned width) {
  std::uint32_t n=0;
  for(unsigned i=0;i<width;++i) n|=std::to_integer<std::uint32_t>(b[p+i])<<(8*i);
  return n;
}
std::string repaired(std::string_view raw) {
  std::string out;
  for(std::size_t i=0;i<raw.size();) {
    const auto c=static_cast<unsigned char>(raw[i]);
    const std::size_t n=c<128?1:c>=0xc2&&c<=0xdf?2:c>=0xe0&&c<=0xef?3:c>=0xf0&&c<=0xf4?4:0;
    if(n && i+n<=raw.size() && text::is_valid_utf8(raw.substr(i,n))) { out.append(raw.substr(i,n)); i+=n; }
    else { out+="\xef\xbf\xbd"; ++i; }
  }
  return out;
}
ZipInputEntry decoded(const asset_zip::EntryInfo& info,bool archive_encoding) {
  ZipInputEntry e; e.info=info;
  const auto& raw=info.raw_name;
  if(info.utf8_flag) {
    e.path=repaired(raw); e.name_encoding="utf-8(bit11)";
    if(!text::is_valid_utf8(raw)) { e.encoding_exact=false; e.problem_code="name_invalid_utf8"; }
    return e;
  }
  const auto extra=std::span(info.central_extra);
  for(std::size_t p=0;p+4<=extra.size();) {
    const auto id=little(extra,p,2), size=little(extra,p+2,2); p+=4;
    if(size>extra.size()-p) break; // The structural reader has already rejected malformed extras.
    if(id==0x7075) {
      const auto crc=static_cast<std::uint32_t>(::crc32(0,reinterpret_cast<const Bytef*>(raw.data()),static_cast<uInt>(raw.size())));
      if(size>=5 && extra[p]==std::byte{1} && little(extra,p+1,4)==crc) {
        const std::string value(reinterpret_cast<const char*>(extra.data()+p+5),size-5);
        if(text::is_valid_utf8(value)) { e.path=value; e.name_encoding="utf-8(0x7075)"; return e; }
        e.problem_code="name_invalid_utf8";
      } else e.problem_code="unicode_path_crc_mismatch";
    }
    p+=size;
  }
  const auto bytes=std::span(reinterpret_cast<const std::uint8_t*>(raw.data()),raw.size());
  e.legacy_name=!text::is_ascii(bytes);
  if(archive_encoding && e.legacy_name)return e; // The archive-wide pass resolves every legacy record together.
  const auto guess=text::guess_name_encoding(bytes);
  e.path=guess.utf8; e.encoding_exact=guess.exact;
  if(guess.exact) e.name_encoding="utf-8(valid)";
  else { e.name_encoding=std::string(text::codepage_name(guess.codepage))+"(heuristic)"; e.encoding_confidence=guess.confidence; }
  return e;
}
std::string path_key(std::string_view p,asset_zip::EntryKind kind) {
  if(kind==asset_zip::EntryKind::directory && p.ends_with('/')) p.remove_suffix(1);
  return unicode::path_collision_key(p);
}
bool unsafe(std::string_view p,asset_zip::EntryKind kind) {
  if(kind==asset_zip::EntryKind::directory && p.ends_with('/')) p.remove_suffix(1);
  if(p.empty() || p.front()=='/' || p.find('\\')!=p.npos || p.find(':')!=p.npos) return true;
  for(std::size_t i=0;i<p.size();++i) {
    const auto c=static_cast<unsigned char>(p[i]);
    if(c<32 || c==127 || (c==0xc2 && i+1<p.size() && static_cast<unsigned char>(p[i+1])>=0x80 && static_cast<unsigned char>(p[i+1])<=0x9f)) return true;
  }
  for(std::size_t pos=0;pos<=p.size();) {
    auto end=p.find('/',pos); if(end==p.npos) end=p.size();
    const auto part=p.substr(pos,end-pos);
    if(part.empty() || part=="." || part=="..") return true;
    if(end==p.size()) break;
    pos=end+1;
  }
  return false;
}
class TimedSource final : public asset_zip::RandomAccessSource {
 public:
  // Declared first so it is destroyed last: a temporary file is removed only after its handle closes.
  std::shared_ptr<void> keep;
  std::shared_ptr<const asset_zip::RandomAccessSource> source;
  std::function<void()> check;
  std::uint64_t size() const noexcept override { return source->size(); }
  Result<std::size_t> read_at(std::uint64_t offset,std::span<std::byte> output) const override {
    return checked<std::size_t>([&] {
      check();
      const auto result=source->read_at(offset,output);
      check();
      return take(result);
    });
  }
};
// A Stored nested archive read in place inside its parent.
class RangeSource final : public asset_zip::RandomAccessSource {
 public:
  RangeSource(std::shared_ptr<const asset_zip::RandomAccessSource> s,std::uint64_t o,std::uint64_t n):source(std::move(s)),offset(o),length(n) {}
  std::uint64_t size() const noexcept override { return length; }
  Result<std::size_t> read_at(std::uint64_t at,std::span<std::byte> output) const override {
    if(at>=length) return std::size_t{0};
    const auto n=static_cast<std::size_t>(std::min<std::uint64_t>(output.size(),length-at));
    return source->read_at(offset+at,output.first(n));
  }
 private:
  std::shared_ptr<const asset_zip::RandomAccessSource> source;
  std::uint64_t offset, length;
};
struct TempFile {
  std::filesystem::path path;
  std::uint64_t bytes=0;
  std::function<void(std::uint64_t)> release;
  ~TempFile() {
    std::error_code ignored;
    std::filesystem::remove(path,ignored);
    if(release) release(bytes);
  }
};
std::filesystem::path nested_label(std::filesystem::path parent,std::size_t index) {
  parent+="!"+std::to_string(index);
  return parent;
}
} // namespace
struct ZipInputJob::Impl {
  ZipInputLimits limits;
  ZipInputHooks hooks;
  asset_zip::ReadBudget bytes;
  mutable std::mutex mutex;
  std::map<std::filesystem::path,std::chrono::steady_clock::time_point> starts;
  std::map<std::filesystem::path,std::filesystem::path> labels;
  std::map<std::filesystem::path,std::pair<text::Codepage,bool>> name_encodings;
  std::string limit;
  std::uint64_t temp_used=0;
  Impl(ZipInputLimits l,ZipInputHooks h):limits(std::move(l)),hooks(std::move(h)),
      bytes(std::min(limits.max_unpacked_bytes,asset_zip::ZipLimits{}.max_entry_bytes)) {
    const asset_zip::ZipLimits ceiling;
    limits.zip.max_entries=std::min(limits.zip.max_entries,ceiling.max_entries);
    limits.zip.max_directory_bytes=std::min(limits.zip.max_directory_bytes,ceiling.max_directory_bytes);
    limits.zip.max_name_bytes=std::min(limits.zip.max_name_bytes,ceiling.max_name_bytes);
    limits.zip.max_entry_bytes=std::min(limits.zip.max_entry_bytes,ceiling.max_entry_bytes);
    limits.max_unpacked_bytes=std::min(limits.max_unpacked_bytes,ceiling.max_entry_bytes);
    limits.max_depth=std::min(limits.max_depth,unconditional_max_depth);
  }
  void reserve_temp(std::uint64_t n) {
    bool over=false;
    std::uint64_t current=0;
    {
      const std::lock_guard lock(mutex);
      over=n>limits.max_temp_bytes || temp_used>limits.max_temp_bytes-n;
      if(!over) temp_used+=n;
      current=temp_used;
    }
    if(over) exceeded("max_temp_bytes");
    if(hooks.on_temporary_bytes)hooks.on_temporary_bytes(current);
  }
  void release_temp(std::uint64_t n) noexcept {
    const std::lock_guard lock(mutex); temp_used-=std::min(temp_used,n);
  }
  void mark(std::string name) {
    const std::lock_guard lock(mutex); if(limit.empty()) limit=std::move(name);
  }
  [[noreturn]] void exceeded(std::string name,const Error* cause=nullptr) {
    const auto original=cause?*cause:failure(Errc::resource_exhausted,std::string("am.")+"archive.limit."+name);
    mark(std::move(name));
    throw failure(Errc::unsupported,"am.import.archive.limit_exceeded").caused_by(original);
  }
  void check(const std::filesystem::path& path) {
    if(hooks.cancelled && hooks.cancelled()) throw failure(Errc::cancelled,"am.import.cancelled");
    const auto now=hooks.clock?hooks.clock():std::chrono::steady_clock::now();
    bool timed_out=false;
    std::string failed;
    {
      const std::lock_guard lock(mutex);
      auto key=path.lexically_normal();
      if(const auto label=labels.find(key);label!=labels.end())key=label->second;
      const auto [at,inserted]=starts.try_emplace(key,now);
      (void)inserted;
      timed_out=now-at->second>=limits.max_seconds_per_container;
      failed=limit;
    }
    if(!failed.empty()) exceeded(std::move(failed));
    if(timed_out) exceeded("max_seconds_per_container");
  }
  void output(std::uint64_t compressed,std::uint64_t produced) {
    // The warm-up output threshold is a hypothesis (O-17), not a format limit.
    constexpr std::uint64_t ratio_warmup=1024*1024;
    if(produced>ratio_warmup && static_cast<long double>(produced)>
        static_cast<long double>(compressed)*limits.max_ratio) exceeded("max_ratio");
  }
};
ZipInputJob::ZipInputJob(ZipInputLimits l,ZipInputHooks h):impl_(std::make_shared<Impl>(std::move(l),std::move(h))) {}
std::uint64_t ZipInputJob::remaining() const noexcept { return impl_->bytes.remaining(); }
Result<asset_zip::VerificationRead> ZipInputJob::verification(std::shared_ptr<const asset_zip::RandomAccessSource> source,
    const std::filesystem::path& path,std::stop_token stop) const {
  return checked<asset_zip::VerificationRead>([&]() -> Result<asset_zip::VerificationRead> {
    if (!source) return failure(Errc::invalid_argument,"am.archive.invalid_job");
    auto timed=std::make_shared<TimedSource>();
    timed->source=std::move(source);
    timed->check=[state=impl_,path,stop] {
      if (stop.stop_requested()) throw failure(Errc::cancelled,"am.import.cancelled");
      state->check(path);
    };
    asset_zip::VerificationRead read;
    read.source=timed;
    read.budget=std::shared_ptr<asset_zip::ReadBudget>(impl_,&impl_->bytes);
    read.checkpoint=[timed,state=impl_,path](const asset_zip::EntryInfo& entry,std::uint64_t produced) {
      return checked<void>([&]() -> Result<void> {
        timed->check();
        if (state->hooks.before_read) take(state->hooks.before_read(path,entry.index));
        timed->check();
        state->output(entry.compressed_size,produced);
        if (produced<entry.uncompressed_size && !state->bytes.remaining()) state->exceeded("max_unpacked_bytes");
        return {};
      });
    };
    return read;
  });
}
std::string ZipInputJob::exceeded_limit() const { const std::lock_guard lock(impl_->mutex); return impl_->limit; }
const ZipInputLimits& ZipInputJob::limits() const noexcept { return impl_->limits; }
Result<void> ZipInputJob::bind_archive_label(const std::filesystem::path& physical,const std::filesystem::path& logical) {
  return checked<void>([&]() -> Result<void> {
    const std::lock_guard lock(impl_->mutex);impl_->labels[physical.lexically_normal()]=logical.lexically_normal();return {};
  });
}
Result<void> ZipInputJob::check_archive(const std::filesystem::path& path,std::stop_token stop) const {
  return checked<void>([&]() -> Result<void> {
    if(stop.stop_requested()) return failure(Errc::cancelled,"am.import.cancelled");
    impl_->check(path); return {};
  });
}
Result<void> ZipInputJob::observe_archive_open(const std::filesystem::path& path) const {
  return checked<void>([&]() -> Result<void> {
    impl_->check(path); if(impl_->hooks.on_open) impl_->hooks.on_open(path); return {};
  });
}
Result<void> ZipInputJob::observe_archive_hash(const std::filesystem::path& path) const {
  return checked<void>([&]() -> Result<void> {impl_->check(path);if(impl_->hooks.on_hash)impl_->hooks.on_hash(path);return {};});
}
Result<void> ZipInputJob::charge_archive(const std::filesystem::path& path,std::size_t index,std::uint64_t bytes,std::stop_token stop) {
  return checked<void>([&]() -> Result<void> {
    take(check_archive(path,stop));
    if(impl_->hooks.before_read) take(impl_->hooks.before_read(path,index));
    if(!impl_->bytes.consume(bytes)) impl_->exceeded("max_unpacked_bytes");
    impl_->check(path); return {};
  });
}
Result<void> ZipInputJob::exceed(std::string name) {
  return checked<void>([&]() -> Result<void> {impl_->exceeded(std::move(name));});
}
Result<void> ZipInputJob::reserve_temporary(std::uint64_t bytes) {
  return checked<void>([&]() -> Result<void> {impl_->reserve_temp(bytes);return {};});
}
void ZipInputJob::release_temporary(std::uint64_t bytes) noexcept {impl_->release_temp(bytes);}
std::uint64_t ZipInputJob::temporary_remaining() const noexcept {
  const std::lock_guard lock(impl_->mutex); return impl_->limits.max_temp_bytes-impl_->temp_used;
}
Result<void> ZipInputJob::select_name_encoding(const std::filesystem::path& label,text::Codepage cp,bool user) {
  return checked<void>([&]() -> Result<void> {
    const std::lock_guard lock(impl_->mutex);impl_->name_encodings.insert_or_assign(label.lexically_normal(),std::make_pair(cp,user));return {};
  });
}
struct ZipInput::Impl {
  asset_zip::ZipArchive zip;
  std::shared_ptr<const asset_zip::RandomAccessSource> source;
  std::filesystem::path path;
  std::shared_ptr<ZipInputJob> job;
  std::vector<ZipInputEntry> entries;
  std::uint64_t depth=1;
  bool temporary=false;
  Impl(asset_zip::ZipArchive z,std::filesystem::path p,std::shared_ptr<ZipInputJob> j):zip(std::move(z)),path(std::move(p)),job(std::move(j)) {}
};
struct ZipInputStream::Impl {
  asset_zip::EntryStream stream;
  std::filesystem::path path;
  std::shared_ptr<ZipInputJob> job;
  std::size_t index;
  std::uint64_t compressed, produced=0;
  std::optional<Error> error;
  Impl(asset_zip::EntryStream s,std::filesystem::path p,std::shared_ptr<ZipInputJob> j,const asset_zip::EntryInfo& e)
    :stream(std::move(s)),path(std::move(p)),job(std::move(j)),index(e.index),compressed(e.compressed_size) {}
};
ZipInput::ZipInput(std::shared_ptr<Impl> p):impl_(std::move(p)) {}
Result<asset_zip::ProbeResult> ZipInput::probe(std::shared_ptr<const asset_zip::RandomAccessSource> original,
    const std::filesystem::path& path,std::shared_ptr<ZipInputJob> job,const manifest::CodecLimits& codec,std::stop_token stop) {
  return checked<asset_zip::ProbeResult>([&]() -> Result<asset_zip::ProbeResult> {
    if(!job || !original) return failure(Errc::invalid_argument,"am.archive.invalid_job");
    auto source=std::make_shared<TimedSource>(); source->source=std::move(original);
    source->check=[job,path] { job->impl_->check(path); };
    asset_zip::ProbeContext context;
    context.budget=&job->impl_->bytes;
    context.stop=stop;
    context.check_deadline=[job,path] { return checked<void>([&]() -> Result<void> {job->impl_->check(path);return {};}); };
    context.check_output=[job,path](const asset_zip::EntryInfo& entry,std::uint64_t produced) {
      return checked<void>([&]() -> Result<void> {job->impl_->check(path);job->impl_->output(entry.compressed_size,produced);return {};});
    };
    context.open_input=[source,job] { return asset_zip::ZipArchive::open(source,job->limits().zip,asset_zip::ZipReadProfile::input); };
    auto result=asset_zip::probe_container(source,job->limits().zip,codec,context);
    const auto cause=!result ? std::optional<Error>(result.error()) : result->error;
    if(cause) {
      const auto& root=cause->root_cause();
      if(root.message_id=="am.archive.limit.manifest_bytes") job->impl_->mark("manifest_bytes");
      else if(root.message_id=="am.zip.limit_exceeded" && !job->remaining()) job->impl_->mark("max_unpacked_bytes");
      if(!result && (result.error().code==Errc::resource_exhausted || result.error().message_id=="am.import.archive.limit_exceeded") && !job->exceeded_limit().empty())
        return asset_zip::ProbeResult{asset_zip::ProbeOutcome::invalid_zip,{},result.error()};
    }
    return result;
  });
}
Result<ZipInput> ZipInput::open(const std::filesystem::path& path,std::shared_ptr<ZipInputJob> job) {
  return checked<ZipInput>([&] {
    if(!job) throw failure(Errc::invalid_argument,"am.archive.invalid_job");
    if(!std::isfinite(job->impl_->limits.max_ratio) || job->impl_->limits.max_ratio<=0)
      throw failure(Errc::invalid_argument,"am.archive.invalid_limits");
    job->impl_->check(path);
    if(job->impl_->hooks.on_open) job->impl_->hooks.on_open(path);
    return open_source(take(asset_zip::import_source(path)),path,std::move(job),1,false);
  });
}
ZipInput ZipInput::open_source(std::shared_ptr<const asset_zip::RandomAccessSource> base,std::filesystem::path path,
    std::shared_ptr<ZipInputJob> job,std::uint64_t depth,bool temporary) {
  {
    auto source=std::make_shared<TimedSource>();
    // A temporary source arrives wrapped with its file owner; keep the owner, re-wrap the reader.
    if(const auto* wrapped=dynamic_cast<const TimedSource*>(base.get())) { source->keep=wrapped->keep; base=wrapped->source; }
    source->source=std::move(base);
    source->check=[job,path] { job->impl_->check(path); };
    auto opened=asset_zip::ZipArchive::open(source,job->impl_->limits.zip,asset_zip::ZipReadProfile::input);
    const auto limit_prefix=std::string("am.")+"archive.limit.";
    if(!opened && opened.error().message_id.starts_with(limit_prefix))
      job->impl_->exceeded(opened.error().message_id.substr(limit_prefix.size()),&opened.error());
    auto zip=take(std::move(opened));
    auto state=std::make_shared<Impl>(std::move(zip),path,std::move(job));
    state->source=std::move(source); state->depth=depth; state->temporary=temporary;
    for(const auto& info:state->zip.entries()) {
      state->job->impl_->check(path);
      state->entries.push_back(decoded(info,state->job->limits().archive_name_encoding));
    }
    if(state->job->limits().archive_name_encoding) {
      std::vector<std::span<const std::uint8_t>> names;
      for(const auto& e:state->entries)if(e.legacy_name)
        names.emplace_back(reinterpret_cast<const std::uint8_t*>(e.info.raw_name.data()),e.info.raw_name.size());
      auto guess=std::make_shared<text::ArchiveEncodingGuess>(text::guess_archive_encoding(names));
      std::optional<std::pair<text::Codepage,bool>> selected;
      {
        const std::lock_guard lock(state->job->impl_->mutex);
        auto key=path.lexically_normal();
        if(const auto at=state->job->impl_->labels.find(key);at!=state->job->impl_->labels.end())key=at->second;
        if(const auto at=state->job->impl_->name_encodings.find(key);at!=state->job->impl_->name_encodings.end())selected=at->second;
      }
      const bool user=selected && selected->second;
      if(selected){guess->chosen=selected->first;guess->exact=!user && selected->first==text::Codepage::utf8;guess->ask=false;}
      const auto cp=guess->chosen.value_or(guess->alternatives.empty()?text::Codepage::cp437:guess->alternatives.front().codepage);
      for(auto& e:state->entries) {
        e.archive_encoding=guess;
        if(!e.legacy_name)continue;
        const auto& raw=e.info.raw_name;
        if(!text::decode_strict({reinterpret_cast<const std::uint8_t*>(raw.data()),raw.size()},cp,e.path))
          throw failure(Errc::invalid_argument,"am.archive.name_encoding_invalid");
        e.encoding_exact=guess->exact;
        e.name_encoding=std::string(text::codepage_name(cp))+(user?"(user)":guess->exact?"(valid)":"(heuristic)");
        e.encoding_confidence.reset();
      }
    }
    std::map<std::string,std::vector<std::size_t>> raw_names, keys;
    for(auto& e:state->entries) {
      const auto& info=e.info;
      state->job->impl_->check(path);
      if(unsafe(e.path,info.kind)) e.path_problem="unsafe_entry_path";
      raw_names[info.raw_name].push_back(info.index);
      keys[path_key(e.path,info.kind)].push_back(info.index);
    }
    for(const auto& [key,indices]:keys) if(indices.size()>1) {
      (void)key;
      for(const auto i:indices) if(state->entries[i].path_problem.empty()) state->entries[i].path_problem="case_collision";
    }
    for(const auto& [key,indices]:raw_names) if(indices.size()>1) {
      (void)key;
      for(const auto i:indices) if(state->entries[i].path_problem!="unsafe_entry_path") state->entries[i].path_problem="duplicate_entry_name";
    }
    state->job->impl_->check(path);
    return ZipInput(std::move(state));
  }
}
std::span<const ZipInputEntry> ZipInput::entries() const noexcept { return impl_->entries; }
std::uint64_t ZipInput::depth() const noexcept { return impl_->depth; }
bool ZipInput::temporary() const noexcept { return impl_->temporary; }
const std::filesystem::path& ZipInput::label() const noexcept { return impl_->path; }
Result<ZipInput> ZipInput::open_nested(std::size_t index,const std::filesystem::path& temp_dir,std::stop_token stop) const {
  return checked<ZipInput>([&] {
    auto& job=*impl_->job->impl_;
    job.check(impl_->path);
    if(index>=entries().size()) throw failure(Errc::invalid_argument,"am.archive.invalid_index");
    if(impl_->depth>=job.limits.max_depth) job.exceeded("max_depth");
    const auto& info=entries()[index].info;
    auto parent_label=impl_->path;
    {
      const std::lock_guard lock(job.mutex);
      if(const auto at=job.labels.find(parent_label.lexically_normal());at!=job.labels.end())parent_label=at->second;
    }
    auto label=nested_label(parent_label,index);
    std::array<std::byte,65536> bytes{};
    if(info.method!=0 && temp_dir.empty()) throw failure(Errc::unsupported,"am.archive.temp_unavailable");
    auto stream=take(open_entry(index));
    if(info.method==0 && !info.encrypted) {
      // One pass verifies the CRC of the bytes that are then read in place.
      for(;;) {
        if(stop.stop_requested()) throw failure(Errc::cancelled,"am.import.cancelled");
        if(!take(stream.read(bytes))) break;
      }
      const auto range=take(impl_->zip.raw_range(index));
      if(range.length!=info.uncompressed_size) throw failure(Errc::corrupt_data,"am.archive.nested_range_mismatch");
      return open_source(std::make_shared<RangeSource>(impl_->source,range.offset,range.length),std::move(label),impl_->job,impl_->depth+1,false);
    }
    if(temp_dir.empty()) throw failure(Errc::unsupported,"am.archive.temp_unavailable");
    std::filesystem::create_directories(temp_dir);
    auto file=std::make_shared<TempFile>();
    file->path=temp_dir/(Uuid::v4().to_string()+".zip");
    file->release=[job=impl_->job](std::uint64_t n) { job->impl_->release_temp(n); };
    {
      std::ofstream out(file->path,std::ios::binary|std::ios::trunc);
      if(!out) throw failure(Errc::io_error,"am.archive.temp_write_failed");
      for(;;) {
        if(stop.stop_requested()) throw failure(Errc::cancelled,"am.import.cancelled");
        const auto n=take(stream.read(bytes));
        if(!n) break;
        job.reserve_temp(n); file->bytes+=n;
        out.write(reinterpret_cast<const char*>(bytes.data()),static_cast<std::streamsize>(n));
        if(!out) throw failure(Errc::io_error,"am.archive.temp_write_failed");
      }
      out.close();
      if(!out) throw failure(Errc::io_error,"am.archive.temp_write_failed");
    }
    auto timed=std::make_shared<TimedSource>();
    timed->source=take(asset_zip::import_source(file->path));
    timed->keep=std::move(file);
    return open_source(std::move(timed),std::move(label),impl_->job,impl_->depth+1,true);
  });
}
Result<ZipInput> open_snapshot(const ZipInputSnapshot& snapshot,std::shared_ptr<ZipInputJob> job,std::stop_token stop) {
  if(!snapshot.parent) return ZipInput::open(snapshot.path,std::move(job));
  auto parent=open_snapshot(*snapshot.parent,job,stop);
  if(!parent) return parent.error();
  return parent->open_nested(snapshot.parent_index,snapshot.temp_dir,stop);
}
const asset_zip::ArchiveSummary& ZipInput::summary() const noexcept { return impl_->zip.summary(); }
std::uint64_t ZipInput::size() const noexcept {return impl_->source->size();}
std::vector<ZipInputIdentity> ZipInput::identity() const {
  std::vector<ZipInputIdentity> result; result.reserve(entries().size());
  for(const auto& e:entries()) result.push_back({e.info.raw_name,e.path,e.name_encoding,e.info.uncompressed_size,
    e.info.compressed_size,e.info.crc32,e.info.method,e.info.kind,e.info.encrypted});
  return result;
}
Result<std::string> ZipInput::sha256(std::stop_token stop) const {
  return checked<std::string>([&] {
    auto hash=take(asset_zip::Sha256::create());
    std::array<std::byte,65536> bytes{};
    std::uint64_t offset=0;
    while(offset<impl_->source->size()) {
      if(stop.stop_requested()) throw failure(Errc::cancelled,"am.import.cancelled");
      const auto n=take(impl_->source->read_at(offset,bytes));
      if(!n) throw failure(Errc::conflict,"am.archive.source_changed");
      const auto updated=hash.update(std::span(bytes).first(n)); if(!updated) throw updated.error();
      offset+=n;
    }
    const auto digest=take(hash.finish());
    constexpr char digits[]="0123456789abcdef";
    std::string result;
    for(const auto b:digest) { const auto n=std::to_integer<unsigned>(b); result+=digits[n>>4]; result+=digits[n&15]; }
    return result;
  });
}
Result<ZipInputStream> ZipInput::open_entry(std::size_t index,bool sha) const {
  return checked<ZipInputStream>([&] {
    impl_->job->impl_->check(impl_->path);
    if(index>=entries().size()) throw failure(Errc::invalid_argument,"am.archive.invalid_index");
    const auto& e=entries()[index].info;
    if(e.kind!=asset_zip::EntryKind::regular)
      throw failure(Errc::unsupported,e.kind==asset_zip::EntryKind::symlink ? "am.archive.link_not_followed" : "am.archive.special_not_materialized");
    auto opened=impl_->zip.open_entry(index,impl_->job->impl_->bytes,sha);
    if(!opened && opened.error().message_id=="am.zip.limit_exceeded" && impl_->job->remaining()==0)
      impl_->job->impl_->exceeded("max_unpacked_bytes",&opened.error());
    auto stream=take(std::move(opened));
    return ZipInputStream(std::make_unique<ZipInputStream::Impl>(std::move(stream),impl_->path,impl_->job,e));
  });
}
ZipInputStream::ZipInputStream(std::unique_ptr<Impl> p):impl_(std::move(p)) {}
ZipInputStream::ZipInputStream(ZipInputStream&&) noexcept=default;
ZipInputStream& ZipInputStream::operator=(ZipInputStream&&) noexcept=default;
ZipInputStream::~ZipInputStream()=default;
Result<std::size_t> ZipInputStream::read(std::span<std::byte> output) {
  if(impl_->error) return *impl_->error;
  auto result=checked<std::size_t>([&] {
    auto& job=*impl_->job->impl_;
    job.check(impl_->path);
    if(job.hooks.before_read) {
      const auto r=job.hooks.before_read(impl_->path,impl_->index);
      job.check(impl_->path);
      if(!r) throw r.error();
    }
    const auto r=impl_->stream.read(output);
    job.check(impl_->path);
    if(!r && r.error().message_id=="am.zip.limit_exceeded" && job.bytes.remaining()==0) job.exceeded("max_unpacked_bytes",&r.error());
    const auto n=take(r);
    impl_->produced+=n;
    job.output(impl_->compressed,impl_->produced);
    job.check(impl_->path);
    return n;
  });
  if(!result) impl_->error=result.error();
  return result;
}
std::optional<asset_zip::EntryVerification> ZipInputStream::verification() const noexcept { return impl_->stream.verification(); }
Result<std::vector<std::byte>> ZipInput::sample(std::size_t index,std::size_t count) const {
  return checked<std::vector<std::byte>>([&] {
    auto stream=take(open_entry(index));
    std::vector<std::byte> bytes(count);
    std::size_t done=0;
    while(done<count) { const auto n=take(stream.read(std::span(bytes).subspan(done))); if(!n) break; done+=n; }
    bytes.resize(done);
    return bytes;
  });
}
std::string_view zip_input_failure_kind(const Error& e) noexcept {
  if(e.code==Errc::unsupported) return "unsupported";
  if(e.code==Errc::resource_exhausted || e.code==Errc::cancelled || e.code==Errc::io_error || e.code==Errc::not_found) return "incomplete";
  return "invalid";
}
} // namespace am::archive
