#pragma once
// Forced include in the private Windows measurement builds only.
#if defined(AM_T090) && _MSVC_LANG >= 202002L
#include <atomic>
#include <chrono>
#include <cstdio>

namespace t090 {
using Tick = long long;
inline Tick now() {
  return std::chrono::duration_cast<std::chrono::nanoseconds>(
      std::chrono::steady_clock::now().time_since_epoch()).count();
}
enum Step { setup, resource, prepare, host, lock, preflight, pack, digest, written, verify, commit, index, steps };
enum Phase { rest, read, temp, write, flush, sha, crc, trial, deflate, inflate, pipe, minhash, cache, phases };
struct Cell { Tick ns{}, bytes{}; };
struct Profile {
  Cell cells[steps][phases]{};
  Tick start{}, last{};
  Step step{};
  Phase phase{};
  void change(Step s, Phase p) {
    auto t = now();
    cells[step][phase].ns += t - last;
    last = t;
    step = s;
    phase = p;
  }
};
inline thread_local Profile* current = nullptr;
struct Job {
  Profile data;
  Job() {
    current = &data;
    data.start = data.last = now();
  }
  ~Job() {
    data.change(setup, rest);
    current = nullptr;
    for (int i = 0; i < steps; ++i)
      for (int j = 0; j < phases; ++j) {
        auto c = data.cells[i][j];
        if (c.ns || c.bytes)
          std::fprintf(stderr, "T090 %lld %lld %d %d %lld %lld\n", data.start, data.last, i, j, c.ns, c.bytes);
      }
  }
};
struct Scope {
  Step previous{};
  Phase parent{};
  explicit Scope(Step s) { enter(s, rest); }
  explicit Scope(Phase p, Tick bytes = 0) {
    if (current) {
      enter(current->step, p);
      current->cells[current->step][p].bytes += bytes;
    }
  }
  void enter(Step s, Phase p) {
    if (!current) return;
    previous = current->step;
    parent = current->phase;
    current->change(s, p);
  }
  ~Scope() { if (current) current->change(previous, parent); }
};
inline void step(Step s) { if (current) current->change(s, rest); }

// COM callbacks can run on decoder threads. Report their inclusive durations
// separately, never add them to the client's wall time.
inline std::atomic<Tick> reading{}, sending{}, input{}, output{};
struct Callback {
  std::atomic<Tick>& total;
  Tick start = now();
  ~Callback() { total += now() - start; }
};
} // namespace t090
#endif
