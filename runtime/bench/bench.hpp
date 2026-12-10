#pragma once

// GAME-061: the core benchmark's shared pieces: timing, result checksums and rows.

#include "vecto_runtime/instance.hpp"

#include <chrono>
#include <cstdint>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace vecto_runtime::bench {

// FNV-1a over raw bytes: a changed result bit changes the checksum.
class Checksum final {
 public:
  void add(const void* data, std::size_t size) noexcept {
    const auto* bytes = static_cast<const std::uint8_t*>(data);
    for (std::size_t index = 0; index < size; ++index) {
      value_ ^= bytes[index];
      value_ *= 0x100000001b3ull;
    }
  }
  template <class T>
  void add(std::span<const T> values) noexcept {
    add(values.data(), values.size_bytes());
  }
  // Every buffer a pose produces: world transforms, vertices, indices and draw items.
  void add(const Pose& pose) noexcept {
    add(pose.world());
    add(pose.vertices());
    add(pose.indices());
    add(pose.draws());
  }
  std::uint64_t value() const noexcept {
    return value_;
  }

 private:
  std::uint64_t value_ = 0xcbf29ce484222325ull;
};

// One measured row: per-run times in microseconds per frame.
struct Row {
  Row(std::string id_, std::string what_, std::string input_, double target_us_ = 0)
      : id(std::move(id_)), what(std::move(what_)), input(std::move(input_)), target_us(target_us_) {}

  std::string id;
  std::string what;
  std::string input;  // which sample or built-in character, and its size
  double target_us = 0;  // 0: no target in the plan (a sub-timing or an extra row)
  std::vector<double> runs_us;
  std::uint64_t checksum = 0;
  bool has_checksum = false;
};

struct Settings {
  int runs = 31;
  int frames = 240;
  bool quick = false;
};

using Clock = std::chrono::steady_clock;

inline double microseconds(Clock::time_point from, Clock::time_point to) noexcept {
  return std::chrono::duration<double, std::micro>(to - from).count();
}

// Runs `frame(k)` for k = 0 .. frames - 1 `runs` times after one warm-up pass; returns the
// time per frame of each run in microseconds.
template <class Frame>
std::vector<double> time_frames(const Settings& settings, int frames, Frame&& frame) {
  for (int k = 0; k < frames; ++k) {
    frame(k);
  }
  std::vector<double> result;
  result.reserve(static_cast<std::size_t>(settings.runs));
  for (int run = 0; run < settings.runs; ++run) {
    const Clock::time_point from = Clock::now();
    for (int k = 0; k < frames; ++k) {
      frame(k);
    }
    const Clock::time_point to = Clock::now();
    result.push_back(microseconds(from, to) / static_cast<double>(frames));
  }
  return result;
}

// The Live Mesh sub-timings (bench_live_mesh.cpp): where a Live Mesh frame spends its time.
void live_mesh_rows(const Settings& settings, const Character& character, std::vector<Row>& rows);

}  // namespace vecto_runtime::bench
