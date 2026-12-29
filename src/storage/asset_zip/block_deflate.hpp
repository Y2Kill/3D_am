#pragma once
#include "deflate_bound.hpp"
#include "writer_internal.hpp"
#include <semaphore>
#include <thread>

namespace am::asset_zip::detail {
// Hypotheses for T-090. Block boundaries depend only on the input length.
inline constexpr U64 parallel_threshold = 8ULL << 20;
class BlockDeflate {
  static constexpr std::size_t block_size = 512 * 1024;
  static constexpr std::size_t history = 32768;

  // One reusable input/output pair per CPU. Workers never touch the sink.
  struct Lane {
    std::array<std::byte, history> dictionary;
    std::array<std::byte, block_size> input;
    std::array<std::byte, deflate_bound(block_size)> output;
    std::size_t size = 0, produced = 0;
    int level;
    bool first = false, last = false;
    std::exception_ptr failure;
    std::counting_semaphore<2> start{0}; // A job and a possible stop wakeup.
    std::binary_semaphore done{0};
    std::jthread worker;

    explicit Lane(int compression_level, bool background) : level(compression_level) {
      if (background) worker = std::jthread([this](std::stop_token stop) {
        for (;;) {
          start.acquire();
          if (stop.stop_requested()) return;
          try { encode(); } catch (...) { failure = std::current_exception(); }
          done.release();
        }
      });
    }
    ~Lane() {
      if (worker.joinable()) {
        worker.request_stop();
        start.release();
        worker.join();
      }
    }
    void encode() {
      zng_stream stream{};
      const auto status = zng_deflateInit2(&stream, level, Z_DEFLATED, -15, 8, Z_DEFAULT_STRATEGY);
      if (status == Z_MEM_ERROR) throw write_oom();
      if (status != Z_OK) throw invalid_state();
      struct End { zng_stream* s; ~End() { zng_deflateEnd(s); } } end{&stream};
      if (!first && zng_deflateSetDictionary(&stream, reinterpret_cast<const uint8_t*>(dictionary.data()),
                                              static_cast<uint32_t>(history)) != Z_OK)
        throw invalid_state();
      stream.next_in = reinterpret_cast<const uint8_t*>(input.data());
      stream.avail_in = static_cast<uint32_t>(size);
      stream.next_out = reinterpret_cast<uint8_t*>(output.data());
      stream.avail_out = static_cast<uint32_t>(output.size());
      // Z_SYNC_FLUSH terminates a non-final segment with a byte-aligned
      // empty stored block. Only the last segment sets BFINAL.
      const auto result = zng_deflate(&stream, last ? Z_FINISH : Z_SYNC_FLUSH);
      if (result == Z_MEM_ERROR) throw write_oom();
      if (result != (last ? Z_STREAM_END : Z_OK) || stream.avail_in || !stream.avail_out)
        write_fail(Errc::io_error, "am.zip.io_error", "Block Deflate failed");
      produced = output.size() - stream.avail_out;
    }
  };
  std::vector<std::unique_ptr<Lane>> lanes_;
  std::array<std::byte, history> dictionary_;
  U64 remaining_;
  std::size_t pending_ = 0;
  bool first_ = true;

  template<class Emit> void drain(Emit& emit) {
    for (std::size_t i = 0; i < pending_; ++i) {
      auto& lane = *lanes_[i];
      if (lane.worker.joinable()) lane.done.acquire();
      if (lane.failure) std::rethrow_exception(lane.failure);
      emit(std::span(lane.output).first(lane.produced));
      lane.size = 0;
    }
    pending_ = 0;
  }

 public:
  BlockDeflate(U64 size, unsigned slots, int level) : remaining_(size) {
    // Cap scratch space on high-core-count machines (T-090 hypothesis).
    const auto count = std::clamp(slots, 1u, 32u);
    for (unsigned i = 0; i < count; ++i)
      lanes_.push_back(std::make_unique<Lane>(level, i + 1 < count));
  }
  template<class Emit> void append(Bytes bytes, Emit emit) {
    while (!bytes.empty()) {
      auto& lane = *lanes_[pending_];
      const auto n = std::min(bytes.size(), block_size - lane.size);
      std::memcpy(lane.input.data() + lane.size, bytes.data(), n);
      lane.size += n;
      remaining_ -= n;
      bytes = bytes.subspan(n);
      if (lane.size != block_size && remaining_) continue;
      lane.first = first_;
      lane.last = remaining_ == 0;
      if (!first_) lane.dictionary = dictionary_;
      if (!lane.last) std::copy_n(lane.input.end() - history, history, dictionary_.begin());
      first_ = false;
      if (lane.worker.joinable()) lane.start.release();
      else lane.encode();
      ++pending_;
      if (pending_ == lanes_.size() || !remaining_) drain(emit);
    }
  }
};
}  // namespace am::asset_zip::detail
