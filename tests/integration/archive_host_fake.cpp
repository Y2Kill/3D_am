// A separate fault-injection executable. The production host has no test flags.
#include <array>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <thread>

#include "../../src/storage/archive/host_protocol.hpp"
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif
namespace wire = am::archive::wire;
void send(wire::Type type, std::string_view s) {
  std::array<unsigned char, 8> h{};
  for (unsigned i = 0; i < 4; ++i) {
    h[i] = static_cast<unsigned char>(static_cast<unsigned>(type) >> (8 * i));
    h[i + 4] = static_cast<unsigned char>(s.size() >> (8 * i));
  }
  std::fwrite(h.data(), 1, 8, stdout);
  std::fwrite(s.data(), 1, s.size(), stdout);
  std::fflush(stdout);
}
bool receive() {
  std::array<unsigned char, 8> h{};
  if (std::fread(h.data(), 1, 8, stdin) != 8) return false;
  std::uint32_t size = 0;
  for (unsigned i = 0; i < 4; ++i) size |= std::uint32_t(h[i + 4]) << (8 * i);
  if (size > wire::control_limit) return false;
  std::string body(size, '\0');
  return std::fread(body.data(), 1, size, stdin) == size;
}
int main(int argc, char** argv) {
  (void)argc;
#ifdef _WIN32
  _setmode(_fileno(stdin), _O_BINARY);
  _setmode(_fileno(stdout), _O_BINARY);
#endif
  const auto mode = std::filesystem::path(argv[0]).stem().string();
  if (mode == "hang") {
    std::this_thread::sleep_for(std::chrono::seconds(120));
    return 0;
  }
  if (mode == "crash") return 42;
  if (mode == "garbage") {
    const std::array<unsigned char, 8> bytes{6, 0, 0, 0, 255, 255, 255, 255};
    std::fwrite(bytes.data(), 1, 8, stdout);
    std::fflush(stdout);
    return 0;
  }
  if (mode == "json") {
    send(wire::hello, "{bad");
    return 0;
  }
  send(wire::hello, "{\"protocol\":" + std::string(mode == "protocol" ? "2" : "1") +
                        ",\"engine\":\"7-zip\",\"engine_version\":\"test\",\"engine_sha256\":\"" +
                        std::string(64, '0') + "\"}");
  if (!receive()) return 0;
  if (mode == "bad-last") {
    send(wire::opened,
         "{\"format\":\"rar5\",\"solid\":false,\"used_volumes\":1,\"tail_bytes\":\"0\",\"volumes\":[{\"index\":0,"
         "\"size\":\"8\",\"used\":true,\"first\":true,\"last\":false}],\"entries\":[]}");
    return 0;
  }
  send(wire::opened,
       "{\"format\":\"7z\",\"solid\":false,\"used_volumes\":1,\"tail_bytes\":\"0\",\"volumes\":[{\"index\":0,\"size\":"
       "\"8\",\"used\":true}],"
       "\"entries\":[{"
       "\"index\":0,\"path\":\"../"
       "bad\",\"size\":\"4\",\"packed\":\"1\",\"crc32\":null,\"mtime\":null,\"is_dir\":false,\"encrypted\":false}]}");
  if (!receive()) return 0;
  if (mode == "extract-hang") {
    std::this_thread::sleep_for(std::chrono::seconds(120));
    return 0;
  }
  std::fputs("private debug only\n", stderr);
  std::fflush(stderr);
  send(wire::begin, "{\"index\":0}");
  if (mode == "flood")
    for (;;) send(wire::data, "x");
  send(wire::data, "x");
  send(wire::end, "{\"index\":0,\"result\":\"ok\"}");
  send(wire::done, "{\"ok\":true}");
  return 0;
}
