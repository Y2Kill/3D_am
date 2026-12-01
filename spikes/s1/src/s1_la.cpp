// S1 spike: read an archive (optionally a volume set given in order) with libarchive.
// Usage: s1_la list|test <volume1> [volume2 ...]
// Prints one JSON object. Volumes are passed explicitly, so names never matter.
#include <archive.h>
#include <archive_entry.h>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#include <psapi.h>
#endif

namespace {
std::string json_escape(const char* text) {
  std::string out;
  if (!text) return out;
  for (const unsigned char* p = reinterpret_cast<const unsigned char*>(text); *p; ++p) {
    if (*p == '"' || *p == '\\') { out += '\\'; out += static_cast<char>(*p); }
    else if (*p < 0x20) { char buf[8]; std::snprintf(buf, sizeof buf, "\\u%04x", *p); out += buf; }
    else out += static_cast<char>(*p);
  }
  return out;
}
double peak_mib() {
#ifdef _WIN32
  PROCESS_MEMORY_COUNTERS counters{};
  if (GetProcessMemoryInfo(GetCurrentProcess(), &counters, sizeof counters))
    return static_cast<double>(counters.PeakWorkingSetSize) / (1024.0 * 1024.0);
#endif
  return 0;
}
}  // namespace

#ifdef _WIN32
int wmain(int argc, wchar_t** argv) {
  if (argc < 3) { std::fputs("usage: s1_la list|test <volumes...>\n", stderr); return 2; }
  const bool test = std::wstring(argv[1]) == L"test";
  std::vector<const wchar_t*> names(argv + 2, argv + argc);
  names.push_back(nullptr);
#else
int main(int argc, char** argv) {
  if (argc < 3) { std::fputs("usage: s1_la list|test <volumes...>\n", stderr); return 2; }
  const bool test = std::string(argv[1]) == "test";
  std::vector<const char*> names(argv + 2, argv + argc);
  names.push_back(nullptr);
#endif
  const auto started = std::chrono::steady_clock::now();
  archive* reader = archive_read_new();
  archive_read_support_filter_all(reader);
  // S1_FORMAT=rar5|rar|7zip restricts bidding to one format chosen by our own signature check.
  const char* only = std::getenv("S1_FORMAT");
  if (!only || !*only) archive_read_support_format_all(reader);
  else if (std::string(only) == "rar5") archive_read_support_format_rar5(reader);
  else if (std::string(only) == "rar") archive_read_support_format_rar(reader);
  else if (std::string(only) == "7zip") archive_read_support_format_7zip(reader);
  else { std::fputs("unknown S1_FORMAT\n", stderr); return 2; }
  long long entries = 0, files = 0, dirs = 0, encrypted = 0, warnings = 0, short_entries = 0;
  unsigned long long declared = 0, read_bytes = 0;
  std::string format, error, stage = "open";
  int error_errno = 0;
  bool ok = true;
#ifdef _WIN32
  int status = archive_read_open_filenames_w(reader, names.data(), 1 << 20);
#else
  int status = archive_read_open_filenames(reader, names.data(), 1 << 20);
#endif
  if (status != ARCHIVE_OK) {
    ok = false; error = json_escape(archive_error_string(reader)); error_errno = archive_errno(reader);
  } else {
    std::vector<char> buffer(1 << 20);
    for (;;) {
      archive_entry* entry = nullptr;
      stage = "header";
      status = archive_read_next_header(reader, &entry);
      if (status == ARCHIVE_EOF) break;
      if (status == ARCHIVE_WARN) ++warnings;
      else if (status != ARCHIVE_OK) {
        ok = false; error = json_escape(archive_error_string(reader)); error_errno = archive_errno(reader); break;
      }
      if (format.empty() && archive_format_name(reader)) format = json_escape(archive_format_name(reader));
      ++entries;
      if (archive_entry_filetype(entry) == AE_IFDIR) ++dirs; else ++files;
      if (archive_entry_is_encrypted(entry)) ++encrypted;
      if (archive_entry_size_is_set(entry)) declared += static_cast<unsigned long long>(archive_entry_size(entry));
      if (!test || archive_entry_filetype(entry) == AE_IFDIR) continue;
      stage = "data";
      unsigned long long entry_bytes = 0;
      for (;;) {
        const la_ssize_t n = archive_read_data(reader, buffer.data(), buffer.size());
        if (n == 0) break;
        if (n < 0) {
          if (n == ARCHIVE_WARN) { ++warnings; continue; }
          ok = false; error = json_escape(archive_error_string(reader)); error_errno = archive_errno(reader); break;
        }
        read_bytes += static_cast<unsigned long long>(n);
        entry_bytes += static_cast<unsigned long long>(n);
      }
      if (!ok) break;
      if (archive_entry_size_is_set(entry) && entry_bytes != static_cast<unsigned long long>(archive_entry_size(entry))) ++short_entries;
    }
  }
  const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
  std::printf("{\"backend\":\"libarchive\",\"version\":\"%s\",\"mode\":\"%s\",\"ok\":%s,\"format\":\"%s\","
              "\"entries\":%lld,\"files\":%lld,\"dirs\":%lld,\"encrypted\":%lld,\"warnings\":%lld,\"short_entries\":%lld,"
              "\"declared_bytes\":%llu,\"read_bytes\":%llu,\"stage\":\"%s\",\"error\":\"%s\",\"errno\":%d,"
              "\"seconds\":%.3f,\"peak_mib\":%.1f}\n",
              archive_version_details(), test ? "test" : "list", ok ? "true" : "false", format.c_str(),
              entries, files, dirs, encrypted, warnings, short_entries, declared, read_bytes, ok ? "" : stage.c_str(),
              error.c_str(), error_errno, seconds, peak_mib());
  archive_read_free(reader);
  return ok ? 0 : 1;
}
