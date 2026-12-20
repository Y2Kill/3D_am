// The engine is loaded only here, after checking the exact adjacent library.
#ifdef _WIN32
#include <objbase.h>
#include <propidl.h>
#endif
#include <openssl/evp.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#ifdef AM_ARCHIVE_HOST_PROBES
#include <thread>
#endif

#include "../host_protocol.hpp"
// GUID definitions must precede every SDK interface declaration.
// clang-format off
#include "Common/MyInitGuid.h"
#include "7zVersion.h"
#include "7zip/Archive/IArchive.h"
#include "7zip/ICoder.h"
#include "7zip/IPassword.h"
// clang-format on
#include "am/foundation/paths.hpp"
#include "engine_stamp.hpp"
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#else
#include <dlfcn.h>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <unistd.h>

#include <csignal>
#endif

namespace {
namespace fs = std::filesystem;
namespace wire = am::archive::wire;
using wire::Json;
#ifdef AM_ARCHIVE_HOST_PROBES
// T-065, Windows measurement build only. Count actual SDK stream callers,
// excluding idle workers and unrelated threads created by the loader.
void probe(const std::string& fields);
struct StreamProbe {
  std::mutex mutex;
  std::set<std::thread::id> readers, writers;
  UInt32 read_max = 0, write_max = 0, pass = 0;
  void observe(bool read, UInt32 size) {
    std::lock_guard lock(mutex);
    if (!pass) return;
    auto& threads = read ? readers : writers;
    if (threads.insert(std::this_thread::get_id()).second)
      probe("\"pass\":" + std::to_string(pass) + (read ? ",\"reader_count\":" : ",\"writer_count\":") +
            std::to_string(threads.size()));
    auto& peak = read ? read_max : write_max;
    peak = std::max(peak, size);
  }
  void reset() {
    ++pass;
    readers.clear();
    writers.clear();
    read_max = write_max = 0;
  }
} streams_probe;
struct BlockProbe {
  std::string method;
  std::uint64_t bytes = 0, packed = 0;
  UInt32 last = 0;
};
void probe(const std::string& fields) {
  std::fprintf(stderr, "T065 {\"pid\":%lu,%s}\n", GetCurrentProcessId(), fields.c_str());
  std::fflush(stderr);
}
#endif
std::mutex output_mutex;
bool frame(wire::Type type, const void* data, std::size_t n) {
  if (n > (type == wire::data ? wire::data_limit : wire::control_limit)) return false;
  std::array<unsigned char, 8> header{};
  for (unsigned i = 0; i < 4; ++i) {
    header[i] = static_cast<unsigned char>(static_cast<unsigned>(type) >> (8 * i));
    header[i + 4] = static_cast<unsigned char>(n >> (8 * i));
  }
  std::lock_guard lock(output_mutex);
  return std::fwrite(header.data(), 1, 8, stdout) == 8 && std::fwrite(data, 1, n, stdout) == n &&
         std::fflush(stdout) == 0;
}
bool json_frame(wire::Type type, const std::string& s) { return frame(type, s.data(), s.size()); }
void failure(std::string_view id, std::string_view limit = {}) {
  auto text="{\"message_id\":"+wire::quote(id);
  if(!limit.empty()) text+=",\"limit\":"+wire::quote(limit);
  json_frame(wire::error,text+"}");
}
std::string utf8(std::wstring_view text, bool* invalid = nullptr) {
  std::string out;
  for (std::size_t i = 0; i < text.size(); ++i) {
    std::uint32_t c = static_cast<std::uint32_t>(text[i]);
    if (sizeof(wchar_t) == 2 && c >= 0xd800 && c <= 0xdbff && i + 1 < text.size()) {
      const auto lo = static_cast<std::uint32_t>(text[i + 1]);
      if (lo >= 0xdc00 && lo <= 0xdfff) {
        ++i;
        c = 0x10000 + ((c - 0xd800) << 10) + (lo - 0xdc00);
      }
    }
    if ((c >= 0xd800 && c <= 0xdfff) || c > 0x10ffff) {
      if (!invalid) throw std::runtime_error("invalid Unicode");
      *invalid = true;
      c = 0xfffd;
    }
    if (c < 128)
      out += static_cast<char>(c);
    else if (c < 2048) {
      out += static_cast<char>(0xc0 | (c >> 6));
      out += static_cast<char>(0x80 | (c & 63));
    } else if (c < 65536) {
      out += static_cast<char>(0xe0 | (c >> 12));
      out += static_cast<char>(0x80 | ((c >> 6) & 63));
      out += static_cast<char>(0x80 | (c & 63));
    } else if (c <= 0x10ffff) {
      out += static_cast<char>(0xf0 | (c >> 18));
      out += static_cast<char>(0x80 | ((c >> 12) & 63));
      out += static_cast<char>(0x80 | ((c >> 6) & 63));
      out += static_cast<char>(0x80 | (c & 63));
    } else
      throw std::runtime_error("invalid Unicode");
  }
  return out;
}
fs::path from_utf8(const std::string& p) { return fs::path(std::u8string(p.begin(), p.end())); }
std::string digest(const fs::path& p) {
  std::ifstream in(am::paths::native(p), std::ios::binary);
  if (!in) throw std::runtime_error("engine unreadable");
  auto* ctx = EVP_MD_CTX_new();
  if (!ctx) throw std::bad_alloc();
  const auto guard = std::unique_ptr<EVP_MD_CTX, decltype(&EVP_MD_CTX_free)>(ctx, EVP_MD_CTX_free);
  if (EVP_DigestInit_ex(ctx, EVP_sha256(), nullptr) != 1) throw std::runtime_error("SHA init failed");
  std::array<char, 65536> buffer{};
  while (in) {
    in.read(buffer.data(), buffer.size());
    if (EVP_DigestUpdate(ctx, buffer.data(), static_cast<std::size_t>(in.gcount())) != 1)
      throw std::runtime_error("SHA failed");
  }
  if (!in.eof()) throw std::runtime_error("engine read failed");
  std::array<unsigned char, 32> bytes{};
  unsigned length = 0;
  if (EVP_DigestFinal_ex(ctx, bytes.data(), &length) != 1 || length != bytes.size())
    throw std::runtime_error("SHA failed");
  std::string out;
  constexpr char hex[] = "0123456789abcdef";
  for (auto b : bytes) {
    out += hex[b >> 4];
    out += hex[b & 15];
  }
  return out;
}
struct Engine {
  using Create = HRESULT(WINAPI*)(const GUID*, const GUID*, void**);
  using Property = HRESULT(WINAPI*)(UInt32, PROPID, PROPVARIANT*);
  using Count = HRESULT(WINAPI*)(UInt32*);
  Create create = nullptr;
  Property property = nullptr;
  Count count = nullptr;
  BSTR(WINAPI* alloc)(const wchar_t*) = nullptr;
  UINT(WINAPI* length)(BSTR) = nullptr;
  HRESULT(WINAPI* clear)(PROPVARIANT*) = nullptr;
  std::string sha, version;
  explicit Engine(const fs::path& folder) {
    const auto path = folder / AM_ENGINE_FILENAME;
    sha = digest(path);
    if (sha != AM_ENGINE_SHA256) throw std::runtime_error("engine SHA mismatch");
#ifdef _WIN32
    const auto module =
        LoadLibraryExW(path.c_str(), nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
    auto symbol = [&](const char* name) { return reinterpret_cast<void*>(GetProcAddress(module, name)); };
    alloc = &SysAllocString;
    length = &SysStringLen;
    clear = &PropVariantClear;
#else
    const auto module = dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL);
    auto symbol = [&](const char* name) { return dlsym(module, name); };
    alloc = reinterpret_cast<decltype(alloc)>(symbol("SysAllocString"));
    length = reinterpret_cast<decltype(length)>(symbol("SysStringLen"));
    clear = reinterpret_cast<decltype(clear)>(symbol("VariantClear"));
#endif
    if (!module) throw std::runtime_error("engine load failed");
    create = reinterpret_cast<Create>(symbol("CreateObject"));
    property = reinterpret_cast<Property>(symbol("GetHandlerProperty2"));
    count = reinterpret_cast<Count>(symbol("GetNumberOfFormats"));
    if (!create || !property || !count || !alloc || !length || !clear)
      throw std::runtime_error("engine exports missing");
    using ModuleProperty = HRESULT(WINAPI*)(PROPID, PROPVARIANT*);
    const auto module_property = reinterpret_cast<ModuleProperty>(symbol("GetModuleProp"));
    PROPVARIANT metadata{};
    if (!module_property || module_property(NModulePropID::kInterfaceType, &metadata) != S_OK ||
        metadata.vt != VT_UI4 || metadata.ulVal != NModuleInterfaceType::k_IUnknown_VirtDestructor_ThisModule)
      throw std::runtime_error("engine ABI mismatch");
    clear(&metadata);
    if (module_property(NModulePropID::kVersion, &metadata) != S_OK || metadata.vt != VT_UI4)
      throw std::runtime_error("engine version missing");
    const auto minor = metadata.ulVal & 65535;
    version = std::to_string(metadata.ulVal >> 16) + "." + (minor < 10 ? "0" : "") + std::to_string(minor);
    clear(&metadata);
  }
  IInArchive* archive(std::string_view format) {
    UInt32 n = 0;
    if (count(&n) != S_OK) throw std::runtime_error("cannot enumerate formats");
    if (format != "rar4" && format != "rar5" && format != "7z") throw std::runtime_error("unsupported handler request");
    const auto wanted = format == "rar4" ? "Rar" : format == "rar5" ? "Rar5" : "7z";
    for (UInt32 i = 0; i < n; ++i) {
      PROPVARIANT name{};
      if (property(i, NArchive::NHandlerPropID::kName, &name) != S_OK) throw std::runtime_error("handler failed");
      const auto text = name.vt == VT_BSTR ? utf8(std::wstring_view(name.bstrVal, length(name.bstrVal))) : "";
      clear(&name);
      if (text != wanted) continue;
      PROPVARIANT cls{};
      if (property(i, NArchive::NHandlerPropID::kClassID, &cls) != S_OK || cls.vt != VT_BSTR)
        throw std::runtime_error("handler GUID missing");
      GUID id{};
      std::memcpy(&id, cls.bstrVal, sizeof(id));
      clear(&cls);
      IInArchive* out = nullptr;
      if (create(&id, &IID_IInArchive, reinterpret_cast<void**>(&out)) != S_OK || !out)
        throw std::runtime_error("CreateObject failed");
      return out;
    }
    throw std::runtime_error("handler unavailable");
  }
};
struct Prop {
  Engine& engine;
  PROPVARIANT value{};
  ~Prop() { engine.clear(&value); }
  std::optional<std::uint64_t> number() const {
    if (value.vt == VT_UI8) return value.uhVal.QuadPart;
    if (value.vt == VT_UI4) return value.ulVal;
    if (value.vt == VT_FILETIME)
      return (std::uint64_t(value.filetime.dwHighDateTime) << 32) | value.filetime.dwLowDateTime;
    return {};
  }
  bool boolean() const { return value.vt == VT_BOOL && value.boolVal != VARIANT_FALSE; }
  std::string text(bool* invalid = nullptr) const {
    return value.vt == VT_BSTR ? utf8(std::wstring_view(value.bstrVal, engine.length(value.bstrVal)), invalid) : "";
  }
  std::string json_number() const {
    auto n = number();
    return n ? wire::quote(std::to_string(*n)) : "null";
  }
};
#define HOST_REFS(T)                                               \
  std::atomic<ULONG> refs{1};                                      \
  STDMETHOD_(ULONG, AddRef)() noexcept override { return ++refs; } \
  STDMETHOD_(ULONG, Release)() noexcept override {                 \
    const auto n = --refs;                                         \
    if (!n) delete this;                                           \
    return n;                                                      \
  }
// COM lifetime is Release(), never delete through an SDK interface. Preserve
// the upstream non-virtual-destructor ABI rather than adding a virtual slot.
#if defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wnon-virtual-dtor"
#endif
std::shared_ptr<const am::paths::OpenedFile> open_volume(const fs::path& path) {
  auto file=am::paths::open_source(path);
  if (!file) throw std::runtime_error("volume unreadable");
  return std::move(*file);
}
struct Input final : IInStream {
  HOST_REFS(Input)
  std::vector<fs::path> paths;
  std::vector<std::shared_ptr<const am::paths::OpenedFile>> streams;
  std::vector<std::uint64_t> sizes;
  std::uint64_t position = 0, total = 0;
  explicit Input(std::vector<fs::path> p) : paths(std::move(p)) {
    streams.reserve(paths.size());
    for (const auto& path : paths) {
      streams.push_back(open_volume(path));
      const auto n = streams.back()->identity().size;
      if (n > UINT64_MAX - total) throw std::runtime_error("size overflow");
      sizes.push_back(n);
      total += n;
    }
  }
  STDMETHOD(QueryInterface)(REFIID iid, void** out) noexcept override {
    *out = nullptr;
    if (iid == IID_IUnknown || iid == IID_IInStream || iid == IID_ISequentialInStream) {
      *out = static_cast<IInStream*>(this);
      AddRef();
      return S_OK;
    }
    return E_NOINTERFACE;
  }
  STDMETHOD(Read)(void* data, UInt32 n, UInt32* processed) noexcept override {
    if (processed) *processed = 0;
    try {
#ifdef AM_ARCHIVE_HOST_PROBES
      streams_probe.observe(true, n);
#endif
      std::uint64_t offset = position;
      std::size_t file = 0;
      while (file < sizes.size() && offset >= sizes[file]) {
        offset -= sizes[file];
        ++file;
      }
      if (file == sizes.size() || position >= total) return S_OK;
      const auto count=static_cast<std::size_t>(std::min<std::uint64_t>({n,sizes[file]-offset,total-position}));
#ifdef AM_T090
      t090::Callback timer{t090::reading};
      t090::input += count;
#endif
      auto got=streams[file]->read_at(offset,{static_cast<std::byte*>(data),count});
      if (!got || *got!=count) return E_FAIL;
      position += *got;
      if (processed) *processed = static_cast<UInt32>(*got);
      return S_OK;
    } catch (...) {
      return E_FAIL;
    }
  }
  STDMETHOD(Seek)(Int64 offset, UInt32 origin, UInt64* next) noexcept override {
    const auto base = origin == 0 ? 0 : origin == 1 ? position : origin == 2 ? total : UINT64_MAX;
    if (base == UINT64_MAX) return E_INVALIDARG;
    if (offset < 0) {
      const auto amount = std::uint64_t(-(offset + 1)) + 1;
      if (amount > base) return E_INVALIDARG;
      position = base - amount;
    } else {
      if (static_cast<std::uint64_t>(offset) > UINT64_MAX - base) return E_INVALIDARG;
      position = base + static_cast<std::uint64_t>(offset);
    }
    if (next) *next = position;
    return S_OK;
  }
};
struct OpenCallback final : IArchiveOpenCallback, IArchiveOpenVolumeCallback, ICryptoGetTextPassword {
  HOST_REFS(OpenCallback)
  Engine& engine;
  const std::vector<fs::path>& paths;
  std::vector<std::optional<std::uint64_t>>& sizes;
  std::map<std::wstring, std::size_t> names;
  std::size_t used = 1;
  bool missing = false, password = false;
  OpenCallback(Engine& e, const std::vector<fs::path>& p, std::vector<std::optional<std::uint64_t>>& s)
      : engine(e), paths(p), sizes(s) {
    names.emplace(L"archive.rar", 0);
  }
  STDMETHOD(QueryInterface)(REFIID iid, void** out) noexcept override {
    *out = nullptr;
    if (iid == IID_IUnknown || iid == IID_IArchiveOpenCallback)
      *out = static_cast<IArchiveOpenCallback*>(this);
    else if (iid == IID_IArchiveOpenVolumeCallback)
      *out = static_cast<IArchiveOpenVolumeCallback*>(this);
    else if (iid == IID_ICryptoGetTextPassword)
      *out = static_cast<ICryptoGetTextPassword*>(this);
    if (!*out) return E_NOINTERFACE;
    AddRef();
    return S_OK;
  }
  STDMETHOD(SetTotal)(const UInt64*, const UInt64*) noexcept override { return S_OK; }
  STDMETHOD(SetCompleted)(const UInt64*, const UInt64*) noexcept override { return S_OK; }
  STDMETHOD(GetProperty)(PROPID id, PROPVARIANT* out) noexcept override {
    *out = {};
    try {
      if (id == kpidName) {
        out->vt = VT_BSTR;
        out->bstrVal = engine.alloc(L"archive.rar");
        return out->bstrVal ? S_OK : E_OUTOFMEMORY;
      }
      if (id == kpidSize) {
        out->vt = VT_UI8;
        if (!sizes[0]) return E_FAIL;
        out->uhVal.QuadPart = *sizes[0];
      }
      return S_OK;
    } catch (...) {
      return E_OUTOFMEMORY;
    }
  }
  STDMETHOD(GetStream)(const wchar_t* name, IInStream** out) noexcept override {
    *out = nullptr;
    try {
      auto found = names.find(name);
      std::size_t i = 0;
      if (found != names.end())
        i = found->second;
      else {
        if (used >= paths.size()) {
          missing = true;
          return S_FALSE;
        }
        i = used++;
        names.emplace(name, i);
      }
      auto* stream = new Input({paths[i]});
      sizes[i] = stream->total;
      *out = stream;
      return S_OK;
    } catch (...) {
      missing = true;
      return S_FALSE;
    }
  }
  STDMETHOD(CryptoGetTextPassword)(BSTR* out) noexcept override {
    *out = nullptr;
    password = true;
    return E_ABORT;
  }
};
struct Output final : ISequentialOutStream {
  HOST_REFS(Output)
  STDMETHOD(QueryInterface)(REFIID iid, void** out) noexcept override {
    *out = nullptr;
    if (iid == IID_IUnknown || iid == IID_ISequentialOutStream) {
      *out = static_cast<ISequentialOutStream*>(this);
      AddRef();
      return S_OK;
    }
    return E_NOINTERFACE;
  }
  STDMETHOD(Write)(const void* p, UInt32 size, UInt32* processed) noexcept override {
    if (processed) *processed = 0;
    try {
#ifdef AM_ARCHIVE_HOST_PROBES
      streams_probe.observe(false, size);
#endif
#ifdef AM_T090
      t090::Callback timer{t090::sending};
      t090::output += size;
#endif
      const auto* bytes = static_cast<const char*>(p);
      UInt32 left = size;
      while (left) {
        const auto n = std::min<UInt32>(left, wire::data_limit);
        if (!frame(wire::data, bytes, n)) return E_ABORT;
        bytes += n;
        left -= n;
      }
      if (processed) *processed = size;
      return S_OK;
    } catch (...) {
      return E_ABORT;
    }
  }
};
struct ExtractCallback final : IArchiveExtractCallback, ICryptoGetTextPassword {
  HOST_REFS(ExtractCallback)
  std::optional<UInt32> active;
  std::set<UInt32> wanted;
  std::set<UInt32> ended;
  bool password = false, failed = false;
  STDMETHOD(QueryInterface)(REFIID iid, void** out) noexcept override {
    *out = nullptr;
    if (iid == IID_IUnknown || iid == IID_IArchiveExtractCallback)
      *out = static_cast<IArchiveExtractCallback*>(this);
    else if (iid == IID_IProgress)
      *out = static_cast<IProgress*>(this);
    else if (iid == IID_ICryptoGetTextPassword)
      *out = static_cast<ICryptoGetTextPassword*>(this);
    if (!*out) return E_NOINTERFACE;
    AddRef();
    return S_OK;
  }
  STDMETHOD(SetTotal)(UInt64) noexcept override { return S_OK; }
  STDMETHOD(SetCompleted)(const UInt64*) noexcept override { return S_OK; }
  STDMETHOD(GetStream)(UInt32 index, ISequentialOutStream** out, Int32 mode) noexcept override {
    *out = nullptr;
    try {
      if (mode != NArchive::NExtract::NAskMode::kExtract || !wanted.contains(index)) return S_OK;
      if (active) return E_FAIL;
      active = index;
      if (!json_frame(wire::begin, "{\"index\":" + std::to_string(index) + "}")) return E_ABORT;
      *out = new Output;
      return S_OK;
    } catch (...) {
      return E_OUTOFMEMORY;
    }
  }
  STDMETHOD(PrepareOperation)(Int32) noexcept override { return S_OK; }
  void finish(Int32 result) {
    if (!active) return;
    using namespace NArchive::NExtract::NOperationResult;
    const char* name = result == kOK                  ? "ok"
                       : result == kCRCError          ? "crc_error"
                       : result == kDataError         ? "data_error"
                       : result == kUnexpectedEnd     ? "unexpected_end"
                       : result == kUnavailable       ? "unavailable"
                       : result == kUnsupportedMethod ? "unsupported"
                       : result == kWrongPassword     ? "encrypted"
                                                      : "other";
    if (password) name = "encrypted";
    if (result != kOK || password) failed = true;
    json_frame(wire::end, "{\"index\":" + std::to_string(*active) + ",\"result\":" + wire::quote(name) + "}");
    ended.insert(*active);
    active.reset();
  }
  STDMETHOD(SetOperationResult)(Int32 result) noexcept override {
    try {
      finish(result);
      return S_OK;
    } catch (...) {
      return E_OUTOFMEMORY;
    }
  }
  STDMETHOD(CryptoGetTextPassword)(BSTR* out) noexcept override {
    *out = nullptr;
    password = true;
    return E_ABORT;
  }
};
#if defined(__GNUC__)
#pragma GCC diagnostic pop
#endif
std::optional<std::uint64_t> rar5_volume_number(const fs::path& path, std::string_view format) {
  if (format != "rar5") return {};
  std::array<unsigned char, 96> b{};
  auto read=open_volume(path)->read_at(0,std::as_writable_bytes(std::span(b)));
  if (!read) return {};
  const auto size=*read;
  std::size_t p = 12;
  auto vint = [&]() -> std::optional<std::uint64_t> {
    std::uint64_t value = 0;
    for (unsigned shift = 0; shift < 64; shift += 7) {
      if (p >= size) return {};
      auto c = b[p++];
      if (shift == 63 && (c & 0x7e)) return {};
      value |= std::uint64_t(c & 127) << shift;
      if (!(c & 128)) return value;
    }
    return {};
  };
  if (size < 16 || std::memcmp(b.data(), "Rar!\x1a\x07\x01\x00", 8)) return {};
  if (!vint()) return {};
  auto type = vint(), flags = vint();
  if (!type || *type != 1 || !flags) return {};
  if ((*flags & 1) && !vint()) return {};
  if ((*flags & 2) && !vint()) return {};
  auto main = vint();
  if (!main) return {};
  if (!(*main & 1)) return 0;
  if (*main & 2) {
    auto volume = vint();
    if (volume) return volume;
    return {};
  }
  return 0;
}
struct Host {
#ifdef AM_ARCHIVE_HOST_PROBES
  std::vector<std::optional<std::uint64_t>> block_ids;
  std::map<std::uint64_t, BlockProbe> blocks;
  unsigned pass = 0;
#endif
  Engine engine;
  IInArchive* archive = nullptr;
  Input* input = nullptr;
  OpenCallback* callback = nullptr;
  std::vector<fs::path> paths;
  std::vector<std::optional<std::uint64_t>> sizes;
  std::uint64_t tail_bytes = 0;
  bool opened = false;
  explicit Host(const fs::path& folder) : engine(folder) {}
  ~Host() { reset(); }
  void reset() {
    if (archive) {
      archive->Close();
      archive->Release();
      archive = nullptr;
    }
    if (input) {
      input->Release();
      input = nullptr;
    }
    if (callback) {
      callback->Release();
      callback = nullptr;
    }
    opened = false;
  }
  bool open(const Json& request) {
    if (opened) {
      failure("am.archive.host_failed");
      return false;
    }
    const auto format = request.str("format");
    if (format == "split") {
      failure("am.archive.unsupported_split");
      return false;
    }
    if (format != "rar4" && format != "rar5" && format != "7z") {
      failure("am.archive.not_archive");
      return false;
    }
    const auto& volumes = request.at(0, "volumes");
    if (volumes.kind != am::json::Kind::array || volumes.children.empty()) throw std::runtime_error("empty volumes");
    for (auto i : volumes.children) {
      auto p = from_utf8(request.string(request.tree.nodes[i]));
      if (!p.is_absolute()) throw std::runtime_error("nonabsolute volume");
      paths.push_back(std::move(p));
    }
    std::size_t count = 1;
    std::optional<std::uint64_t> extent;
    if (format == "7z") {
      std::array<unsigned char, 32> header{};
      std::size_t prefix = 0;
      for (const auto& path : paths) {
        auto in=am::paths::open_source(path);
        if (!in) break;
        auto got=(*in)->read_at(0,std::as_writable_bytes(std::span(header).subspan(prefix)));
        if (!got) break;
        prefix+=*got;
        if (prefix == header.size()) break;
      }
      if (prefix != header.size()) {
        failure("am.archive.volume_missing");
        return false;
      }
      std::uint32_t crc = 0xffffffffU;
      for (unsigned i = 12; i < 32; ++i) {
        crc ^= header[i];
        for (unsigned bit = 0; bit < 8; ++bit) crc = (crc >> 1) ^ (0xedb88320U & (0U - (crc & 1U)));
      }
      std::uint32_t expected = 0;
      for (unsigned i = 0; i < 4; ++i) expected |= std::uint32_t(header[8 + i]) << (8 * i);
      if ((crc ^ 0xffffffffU) != expected) {
        failure("am.archive.corrupt");
        return false;
      }
      auto little = [&](unsigned offset) {
        std::uint64_t v = 0;
        for (unsigned i = 0; i < 8; ++i) v |= std::uint64_t(header[offset + i]) << (8 * i);
        return v;
      };
      const auto offset = little(12), size = little(20);
      if (offset > UINT64_MAX - 32 || size > UINT64_MAX - 32 - offset) {
        failure("am.archive.corrupt");
        return false;
      }
      const auto needed = 32 + offset + size;
      extent = needed;
      std::uint64_t have = open_volume(paths[0])->identity().size;
      while (have < needed && count < paths.size()) {
        auto n = open_volume(paths[count++])->identity().size;
        if (n > UINT64_MAX - have) throw std::runtime_error("volume size overflow");
        have += n;
      }
      if (have < needed) {
        failure("am.archive.volume_missing");
        return false;
      }
    }
    input = new Input(std::vector<fs::path>(paths.begin(), paths.begin() + static_cast<std::ptrdiff_t>(count)));
    sizes.resize(paths.size());
    for (std::size_t i = 0; i < count; ++i) sizes[i] = input->sizes[i];
    if (extent) {
      if (input->total < *extent) {
        failure("am.archive.volume_missing");
        return false;
      }
      tail_bytes = input->total - *extent;
      input->total = *extent;
    }
    callback = new OpenCallback(engine, paths, sizes);
    callback->used = count;
    archive = engine.archive(format);
#ifdef AM_ARCHIVE_HOST_PROBES
    wchar_t mt[2]{};
    if (format == "7z" && GetEnvironmentVariableW(L"T065_MT", mt, 2) == 1) {
      if (mt[0] < L'1' || mt[0] > L'9') throw std::runtime_error("Invalid probe thread count");
      ISetProperties* settings = nullptr;
      if (archive->QueryInterface(IID_ISetProperties, reinterpret_cast<void**>(&settings)) != S_OK)
        throw std::runtime_error("Engine settings unavailable");
      const wchar_t* name = L"mt";
      PROPVARIANT value{};
      value.vt = VT_UI4;
      value.ulVal = static_cast<ULONG>(mt[0] - L'0');
      const auto result = settings->SetProperties(&name, &value, 1);
      settings->Release();
      if (result != S_OK) throw std::runtime_error("Engine rejected mt");
      probe("\"mt\":" + std::to_string(value.ulVal));
    }
#endif
    const UInt64 offset = 0;
    const auto status = archive->Open(input, &offset, callback);
#ifdef AM_ARCHIVE_HOST_PROBES
    probe("\"open\":" + std::to_string(status) + ",\"format\":" + wire::quote(format));
#endif
    if (status == E_OUTOFMEMORY) {
      failure("am.archive.host_failed");
      return false;
    }
    if (callback->password) {
      failure("am.archive.encrypted");
      return false;
    }
    if (format == "rar5") {
      std::vector<std::uint64_t> numbers;
      for (std::size_t i = 0; i < callback->used; ++i) {
        const auto number = rar5_volume_number(paths[i], format);
        if (!number) { numbers.clear(); break; }
        numbers.push_back(*number);
      }
      // Unknown headers retain the previous engine verdict; never infer a number.
      for (std::size_t i = 0; i < numbers.size(); ++i) {
        if (numbers[i] != i) {
          failure(i != 0 && numbers[i] > i ? "am.archive.volume_missing" : "am.archive.volume_order");
          return false;
        }
      }
    }
    if (status != S_OK) {
      failure(callback->missing   ? "am.archive.volume_missing"
              : status == S_FALSE ? "am.archive.not_archive"
                                  : "am.archive.corrupt");
      return false;
    }
    Prop flags{engine};
    if (archive->GetArchiveProperty(kpidErrorFlags, &flags.value) != S_OK)
      throw std::runtime_error("error flags unavailable");
    if (auto f = flags.number(); f && *f) {
      failure(callback->missing ? "am.archive.volume_missing" : "am.archive.corrupt");
      return false;
    }
    if (callback->missing) {
      failure("am.archive.volume_missing");
      return false;
    }
    UInt32 entries = 0;
    if (archive->GetNumberOfItems(&entries) != S_OK) throw std::runtime_error("directory unavailable");
    if (entries > request.num("max_entries")) {
      failure("am.import.limit_exceeded", "max_entries");
      return false;
    }
    Prop solid{engine};
    archive->GetArchiveProperty(kpidSolid, &solid.value);
    std::string out =
        "{\"format\":" + wire::quote(format) + ",\"solid\":" + (solid.boolean() ? "true" : "false") + ",\"volumes\":[";
    Prop volume_index{engine}, is_volume{engine};
    archive->GetArchiveProperty(kpidVolumeIndex, &volume_index.value);
    archive->GetArchiveProperty(kpidIsVolume, &is_volume.value);
    for (std::size_t i = 0; i < paths.size(); ++i) {
      if (i) out += ',';
      const bool used = i < callback->used;
      if (!sizes[i]) {
        auto file=am::paths::open_source(paths[i]);
        if (file) sizes[i]=(*file)->identity().size;
      }
      out += "{\"index\":" + std::to_string(i) +
             ",\"size\":" + (sizes[i] ? wire::quote(std::to_string(*sizes[i])) : "null") +
             ",\"used\":" + (used ? "true" : "false");
      if (used && format != "7z") {
        std::optional<bool> first;
        if (const auto number = rar5_volume_number(paths[i], format)) first = *number == 0;
        std::optional<bool> last;
        if (callback->used == 1 && is_volume.value.vt == VT_BOOL && !is_volume.boolean()) {
          first = true;
          last = true;
        }
        if (i == 0)
          if (auto number = volume_index.number()) first = *number == 0;
        if (first) out += ",\"first\":" + std::string(*first ? "true" : "false");
        if (last) out += ",\"last\":" + std::string(*last ? "true" : "false");
      }
      out += '}';
    }
    out += "],\"used_volumes\":" + std::to_string(callback->used) +
           ",\"tail_bytes\":" + wire::quote(std::to_string(tail_bytes)) + ",\"entries\":[";
    for (UInt32 i = 0; i < entries; ++i) {
      if (i) out += ',';
      out += "{\"index\":" + std::to_string(i);
      for (auto [id, key] : {std::pair{PROPID(kpidPath), "path"}, std::pair{PROPID(kpidSize), "size"},
                             std::pair{PROPID(kpidPackSize), "packed"}, std::pair{PROPID(kpidCRC), "crc32"},
                             std::pair{PROPID(kpidMTime), "mtime"}, std::pair{PROPID(kpidIsDir), "is_dir"},
                             std::pair{PROPID(kpidEncrypted), "encrypted"}}) {
        Prop prop{engine};
        if (archive->GetProperty(i, id, &prop.value) != S_OK) throw std::runtime_error("entry property failed");
        std::string value;
        if (id == kpidPath) {
          bool invalid = false;
          const auto path = prop.text(&invalid);
          if (invalid) out += ",\"path_invalid\":true";
          if (path.size() > request.num("max_name_bytes")) {
            failure("am.import.limit_exceeded", "max_name_bytes");
            return false;
          }
          value = wire::quote(path);
        } else if (id == kpidIsDir || id == kpidEncrypted)
          value = prop.boolean() ? "true" : "false";
        else
          value = prop.json_number();
        out += ",\"" + std::string(key) + "\":" + value;
      }
      Prop method{engine}, symlink{engine}, hardlink{engine}, copylink{engine}, posix{engine}, attributes{engine};
      if (archive->GetProperty(i, kpidMethod, &method.value) != S_OK ||
          archive->GetProperty(i, kpidSymLink, &symlink.value) != S_OK ||
          archive->GetProperty(i, kpidHardLink, &hardlink.value) != S_OK ||
          archive->GetProperty(i, kpidCopyLink, &copylink.value) != S_OK ||
          archive->GetProperty(i, kpidPosixAttrib, &posix.value) != S_OK ||
          archive->GetProperty(i, kpidAttrib, &attributes.value) != S_OK)
        throw std::runtime_error("entry metadata unavailable");
      if (method.value.vt == VT_BSTR) out += ",\"method_name\":" + wire::quote(method.text());
#ifdef AM_ARCHIVE_HOST_PROBES
      Prop block{engine}, bytes{engine}, packed{engine}, continuation{engine};
      archive->GetProperty(i, kpidSize, &bytes.value);
      archive->GetProperty(i, kpidPackSize, &packed.value);
      block_ids.emplace_back();
      if (bytes.number().value_or(0)) {
        if (format == "7z") {
          archive->GetProperty(i, kpidBlock, &block.value);
          block_ids.back() = block.number();
        } else {
          archive->GetProperty(i, kpidSolid, &continuation.value);
          block_ids.back() = continuation.boolean() && !blocks.empty() ? blocks.rbegin()->first : i;
        }
        if (block_ids.back()) {
          auto& item = blocks[*block_ids.back()];
          item.method = method.text();
          item.last = i;
          item.bytes += *bytes.number();
          item.packed += packed.number().value_or(0);
        }
      }
#endif
      const auto attrs=attributes.number().value_or(0);
      const auto mode=posix.number().value_or((attrs&0x8000U)?attrs>>16:0);
      const auto type = mode & 0170000;
      const bool special = type==0010000 || type==0020000 || type==0060000 || type==0140000;
      const bool is_link = (symlink.value.vt == VT_BSTR && engine.length(symlink.value.bstrVal)) ||
                           (hardlink.value.vt == VT_BSTR && engine.length(hardlink.value.bstrVal)) || type==0120000 ||
                           (copylink.value.vt == VT_BSTR && engine.length(copylink.value.bstrVal)) ||
                           (attrs & 0x400U);
      out += std::string(",\"is_link\":") + (is_link ? "true" : "false");
      out += std::string(",\"is_special\":") + (special ? "true" : "false");
      out += '}';
      if (out.size() > wire::control_limit) {
        failure("am.import.limit_exceeded");
        return false;
      }
    }
    out += "]}";
    opened = true;
#ifdef AM_ARCHIVE_HOST_PROBES
    probe("\"blocks\":" + std::to_string(blocks.size()) + ",\"solid\":" + std::to_string(solid.boolean()) +
          ",\"entries\":" + std::to_string(entries) + ",\"directory\":" + std::to_string(out.size()));
#endif
    return json_frame(wire::opened, out);
  }
  void extract(const Json& request) {
    if (!opened) throw std::runtime_error("archive not open");
    const auto& indices = request.at(0, "indices");
    if (indices.kind != am::json::Kind::array) throw std::runtime_error("invalid indices");
    std::vector<UInt32> list;
    UInt32 count = 0;
    archive->GetNumberOfItems(&count);
    for (auto n : indices.children) {
      auto i = request.number(request.tree.nodes[n]);
      if (i >= count || (!list.empty() && i <= list.back())) throw std::runtime_error("indices out of order");
      list.push_back(static_cast<UInt32>(i));
    }
#ifdef AM_T090
    t090::reading = t090::sending = t090::input = t090::output = 0;
    const auto started = t090::now();
#endif
    auto* cb = new ExtractCallback;
    cb->wanted = {list.begin(), list.end()};
#ifdef AM_ARCHIVE_HOST_PROBES
    ++pass;
    std::set<std::uint64_t> selected;
    for (auto index : list)
      if (block_ids[index]) selected.insert(*block_ids[index]);
    for (auto id : selected) {
      const auto& b = blocks.at(id);
      probe("\"pass\":" + std::to_string(pass) + ",\"block\":" + std::to_string(id) +
            ",\"method\":" + wire::quote(b.method) + ",\"bytes\":" + std::to_string(b.bytes) +
            ",\"packed\":" + std::to_string(b.packed) + ",\"to_end\":" + std::to_string(cb->wanted.contains(b.last)));
    }
    streams_probe.reset();
#endif
    const auto status =
        list.empty() ? S_OK : archive->Extract(list.data(), static_cast<UInt32>(list.size()), false, cb);
#ifdef AM_T090
    std::fprintf(stderr, "T090H %lu %lld %lld %lld %lld %lld\n", GetCurrentProcessId(),
                 t090::now() - started, t090::reading.load(), t090::sending.load(),
                 t090::input.load(), t090::output.load());
    std::fflush(stderr);
#endif
    // A decoder allocation failure says nothing about the integrity of an unfinished entry.
    if (status == E_OUTOFMEMORY) {
      cb->Release();
      failure("am.archive.host_failed");
      return;
    }
    if (cb->active)
      cb->finish(cb->password ? NArchive::NExtract::NOperationResult::kWrongPassword
                              : NArchive::NExtract::NOperationResult::kUnexpectedEnd);
    // Solid decoders can abort before requesting the remaining streams. Each
    // requested item still needs an explicit verdict, never an implicit success.
    for (auto i : list)
      if (!cb->ended.contains(i)) {
        cb->active = i;
        json_frame(wire::begin, "{\"index\":" + std::to_string(i) + "}");
        cb->finish(cb->password ? NArchive::NExtract::NOperationResult::kWrongPassword
                                : NArchive::NExtract::NOperationResult::kUnexpectedEnd);
      }
    const bool good = status == S_OK && !cb->failed && cb->ended.size() == list.size();
#ifdef AM_ARCHIVE_HOST_PROBES
    probe("\"pass\":" + std::to_string(pass) + ",\"extract\":" + std::to_string(status) +
          ",\"ok\":" + std::to_string(good) + ",\"selected\":" + std::to_string(list.size()) +
          ",\"readers\":" + std::to_string(streams_probe.readers.size()) +
          ",\"writers\":" + std::to_string(streams_probe.writers.size()) +
          ",\"read_max\":" + std::to_string(streams_probe.read_max) +
          ",\"write_max\":" + std::to_string(streams_probe.write_max));
#endif
    cb->Release();
    json_frame(wire::done, std::string("{\"ok\":") + (good ? "true" : "false") + "}");
  }
};
fs::path own_directory() {
#ifdef _WIN32
  std::wstring p(32768, L'\0');
  auto n = GetModuleFileNameW(nullptr, p.data(), static_cast<DWORD>(p.size()));
  if (!n || n == p.size()) throw std::runtime_error("executable path failed");
  p.resize(n);
  return fs::path(p).parent_path();
#else
  std::array<char, 65536> p{};
  auto n = readlink("/proc/self/exe", p.data(), p.size());
  if (n <= 0 || static_cast<std::size_t>(n) == p.size()) throw std::runtime_error("executable path failed");
  return fs::path(std::string(p.data(), static_cast<std::size_t>(n))).parent_path();
#endif
}
}  // namespace
int main(int argc, char** argv) {
  try {
#ifdef _WIN32
    _setmode(_fileno(stdin), _O_BINARY);
    _setmode(_fileno(stdout), _O_BINARY);
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
#else
    const auto parent = getppid();
    if (prctl(PR_SET_PDEATHSIG, SIGKILL) != 0 || getppid() != parent || parent == 1) return 2;
    if (argc != 3 || std::string_view(argv[1]) != "--memory-bytes") return 2;
    std::uint64_t bytes = 0;
    const std::string_view s = argv[2];
    auto [end, ec] = std::from_chars(s.data(), s.data() + s.size(), bytes);
    if (ec != std::errc{} || end != s.data() + s.size() || !bytes) return 2;
    rlimit memory{static_cast<rlim_t>(bytes), static_cast<rlim_t>(bytes)};
    if (setrlimit(RLIMIT_AS, &memory) != 0) return 2;
#endif
    (void)argc;
    (void)argv;
    std::unique_ptr<Host> host;
    try {
      host = std::make_unique<Host>(own_directory());
    } catch (const std::exception& e) {
      std::fprintf(stderr, "Archive engine: %s\n", e.what());
      failure("am.archive.host_unavailable");
      return 1;
    }
    if (!json_frame(wire::hello,
                    "{\"protocol\":1,\"engine\":\"7-zip\",\"engine_version\":" + wire::quote(host->engine.version) +
                        ",\"engine_sha256\":" + wire::quote(host->engine.sha) + "}"))
      return 2;
    for (;;) {
      std::array<unsigned char, 8> header{};
      if (std::fread(header.data(), 1, 8, stdin) != 8) return 0;
      auto number = [&](unsigned p) {
        std::uint32_t v = 0;
        for (unsigned i = 0; i < 4; ++i) v |= std::uint32_t(header[p + i]) << (8 * i);
        return v;
      };
      const auto type = number(0), size = number(4);
      if (size > wire::control_limit) return 2;
      std::string body(size, '\0');
      if (std::fread(body.data(), 1, size, stdin) != size) return 2;
      if (type == wire::close || type == wire::cancel) return 0;
      Json request(std::move(body));
      if (type == wire::open) {
        if (!host->open(request)) return 1;
      } else if (type == wire::extract)
        host->extract(request);
      else
        return 2;
    }
  } catch (const std::exception& e) {
    std::fprintf(stderr, "Archive host: %s\n", e.what());
    failure("am.archive.host_failed");
    return 1;
  } catch (...) {
    failure("am.archive.host_failed");
    return 1;
  }
}
