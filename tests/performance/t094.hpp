#pragma once
// Forced include for the private Release profile build only.
#if defined(AM_T094) && _MSVC_LANG >= 202002L
#include <atomic>
#include <chrono>
#include <cstdio>

namespace t094 {
using Tick = long long;
inline Tick now() {
  return std::chrono::duration_cast<std::chrono::nanoseconds>(
      std::chrono::steady_clock::now().time_since_epoch()).count();
}
inline const Tick start = now();
enum Step { other, base, manifest, raw, finish, digest, written, verify, replace, journal, index, steps };
enum Phase { rest, wait, read, write, flush, inflate, crc, sha, phases };
struct Cell { Tick ns{}, bytes{}, calls{}; };
struct Profile {
  Cell cells[steps][phases]{};
  Tick last = now();
  Step step = other;
  Phase phase = rest;
  void change(Step s, Phase p, Tick bytes = 0) {
    const auto t = now();
    cells[step][phase].ns += t - last;
    last = t;
    step = s;
    phase = p;
    auto& target = cells[s][p];
    target.bytes += bytes;
    ++target.calls;
  }
  void dump(const char* label) {
    change(other, rest);
    for (int i = 0; i < steps; ++i)
      for (int j = 0; j < phases; ++j) {
        const auto& c = cells[i][j];
        if (c.ns || c.bytes)
          std::fprintf(stderr, "T094 %s %d %d %lld %lld %lld\n", label, i, j, c.ns, c.bytes, c.calls);
      }
  }
};
inline thread_local Profile* current = nullptr;
struct Run {
  Profile data;
  const bool worker;
  explicit Run(bool auxiliary = false) : worker(auxiliary) {
    current = &data;
    if (worker) data.step = verify;
    else std::fprintf(stderr, "T094 start %lld\n", data.last - start);
  }
  ~Run() {
    current = nullptr;
    data.dump(worker ? "worker" : "main");
  }
};
struct Scope {
  Step step{};
  Phase phase{};
  explicit Scope(Step s) { enter(s, rest, 0); }
  explicit Scope(Phase p, Tick bytes = 0) { if (current) enter(current->step, p, bytes); }
  void enter(Step s, Phase p, Tick bytes) {
    if (!current) return;
    step = current->step;
    phase = current->phase;
    current->change(s, p, bytes);
  }
  ~Scope() { if (current) current->change(step, phase); }
};
inline void set(Step s) { if (current) current->change(s, rest); }
} // namespace t094
#endif
