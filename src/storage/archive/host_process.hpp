#pragma once
#include <memory>
#include <span>
#include <vector>

#include "am/storage/archive/host_client.hpp"
#include "host_protocol.hpp"
namespace am::archive::wire {
struct Frame {
  Type type;
  std::vector<std::byte> body;
};
class Process {
 public:
  static Result<std::unique_ptr<Process>> start(const HostOptions&);
  ~Process();
  Result<void> send(Type, std::string_view, std::stop_token);
  Result<Frame> receive(std::stop_token);
  void terminate() noexcept;

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
  explicit Process(std::unique_ptr<Impl>);
};
std::filesystem::path host_path();
}  // namespace am::archive::wire
