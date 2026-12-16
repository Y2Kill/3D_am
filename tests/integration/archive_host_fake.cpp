// A separate fault-injection executable. The production host has no test flags.
#include <array>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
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
  if(mode=="launch-marker") {std::ofstream(std::filesystem::path(argv[0]).parent_path()/"launched.marker")<<"started";return 42;}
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
  if (mode == "send-hang") std::this_thread::sleep_for(std::chrono::seconds(120));
  if (!receive()) return 0;
  if(mode.starts_with("error-limit-")) {
    const auto id=mode=="error-limit-other"?"am.archive.corrupt":"am.import.limit_exceeded";
    auto body="{\"message_id\":"+wire::quote(id);
    if(mode=="error-limit-type") body+=",\"limit\":12";
    else if(mode=="error-limit-unknown") body+=",\"limit\":\"memory_bytes\"";
    else if(mode!="error-limit-legacy") body+=",\"limit\":\"max_entries\"";
    send(wire::error,body+"}");
    return 0;
  }
  if(mode=="special-conflict-link" || mode=="special-conflict-directory" || mode=="special-type" || mode=="special-entry") {
    auto special=mode=="special-type"?"3":"true";
    send(wire::opened,"{\"format\":\"7z\",\"solid\":false,\"used_volumes\":1,\"tail_bytes\":\"0\",\"volumes\":[{\"index\":0,\"size\":\"8\",\"used\":true}],\"entries\":[{\"index\":0,\"path\":\"pipe\",\"method_name\":\"Copy\",\"size\":\"0\",\"packed\":null,\"crc32\":null,\"mtime\":null,\"encrypted\":false,\"is_special\":"+std::string(special)+",\"is_link\":"+(mode=="special-conflict-link"?"true":"false")+",\"is_dir\":"+(mode=="special-conflict-directory"?"true":"false")+"}]}");
    receive();return 0;
  }
  if (mode == "invalid-path") {
    send(wire::opened,
         "{\"format\":\"7z\",\"solid\":false,\"used_volumes\":1,\"tail_bytes\":\"0\","
         "\"volumes\":[{\"index\":0,\"size\":\"8\",\"used\":true}],\"entries\":["
         "{\"index\":0,\"path\":\"bad-\\ufffd\",\"path_invalid\":true,\"method_name\":\"Copy\","
         "\"is_link\":false,\"size\":\"0\",\"packed\":null,\"crc32\":null,\"mtime\":null,"
         "\"is_dir\":false,\"encrypted\":false},"
         "{\"index\":1,\"path\":\"good.stl\",\"method_name\":\"LZMA2:24\",\"is_link\":true,"
         "\"size\":\"0\",\"packed\":null,\"crc32\":null,\"mtime\":null,\"is_dir\":false,\"encrypted\":false}]}");
    receive();
    return 0;
  }
  if(mode=="unsafe-entries") {
    std::string body="{\"format\":\"7z\",\"solid\":false,\"used_volumes\":1,\"tail_bytes\":\"0\",\"volumes\":[{\"index\":0,\"size\":\"8\",\"used\":true}],\"entries\":[";
    for(unsigned i=0;i<3;++i) {
      if(i)body+=',';
      body+="{\"index\":"+std::to_string(i)+",\"path\":"+wire::quote(i==2?"link.stl":"../bad.stl")+
        ",\"method_name\":\"Copy\",\"is_link\":"+(i==2?"true":"false")+",\"size\":\"4\",\"packed\":\"4\",\"crc32\":null,\"mtime\":null,\"is_dir\":false,\"encrypted\":false}";
    }
    send(wire::opened,body+"]}");
    if(!receive())return 0;
    for(unsigned i=0;i<2;++i) {
      const auto index="{\"index\":"+std::to_string(i);
      send(wire::begin,index+"}");send(wire::data,i?"BBBB":"AAAA");send(wire::end,index+",\"result\":\"ok\"}");
    }
    send(wire::done,"{\"ok\":true}");return 0;
  }
  if(mode=="volume-crc") {
    std::string body=R"({"format":"7z","solid":false,"used_volumes":2,"tail_bytes":"0","volumes":[{"index":0,"size":"8","used":true},{"index":1,"size":"8","used":true}],"entries":[)";
    for(unsigned i=0;i<5;++i) {
      if(i)body+=',';
      body+="{\"index\":"+std::to_string(i)+",\"path\":"+wire::quote(std::to_string(i)+".bin")+
        ",\"method_name\":\"Copy\",\"size\":"+wire::quote(i<3?"4":"0")+
        ",\"packed\":null,\"crc32\":"+(i==0?"2601322737":i==2?"4005042106":"null")+
        ",\"mtime\":null,\"encrypted\":false,\"is_dir\":"+(i==4?"true":"false")+"}";
    }
    send(wire::opened,body+"]}");
    if(!receive())return 0;
    for(unsigned i=0;i<4;++i) {
      const auto index="{\"index\":"+std::to_string(i);
      send(wire::begin,index+"}");
      if(i<3)send(wire::data,i==0?"AAAA":i==1?"BBBB":"CCCC");
      send(wire::end,index+",\"result\":"+wire::quote(i==0?"crc_error":"ok")+"}");
    }
    send(wire::done,"{\"ok\":false}");return 0;
  }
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
