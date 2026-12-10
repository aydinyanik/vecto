#pragma once
#include "vecto/core/document_value_types.hpp"
#include <array>
#include <chrono>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <vector>

namespace vecto::application {
enum class HistogramDomain { encoded_srgb, linear_srgb, luminosity, saturation };
enum class HistogramStatus { pending, ready, empty, stale, unavailable };
struct HistogramSource final {
  std::uint64_t session{};
  core::Uuid owner, stage; // Input immediately before this stage, for this owner.
  friend bool operator==(const HistogramSource&, const HistogramSource&) = default;
};
struct HistogramRequest final {
  HistogramSource source;
  double time{};
  HistogramDomain domain{HistogramDomain::encoded_srgb};
  double minimum{}, maximum{1};
  unsigned bins{256}, sample_budget{4096};
  bool coverage_weighted{true};
  bool color_analysis{};
  struct Pick {
    core::Point world;
    double radius{}; // World-space averaging radius; zero samples one pixel.
    friend bool operator==(const Pick&,const Pick&)=default;
  };
  std::optional<Pick> pick;
  friend bool operator==(const HistogramRequest&, const HistogramRequest&) = default;
};
struct ColorAnalysisResult final {
  // Hue, saturation and linear Rec.709 luminance. No source pixels are retained.
  std::array<std::array<double,256>,3> distribution{};
  std::array<float,64*64> waveform{},vectorscope{};
  std::optional<std::array<double,4>> sample; // Straight linear working RGBA.
};
struct HistogramResult final {
  HistogramRequest request;
  std::uint64_t input_generation{};
  std::array<std::array<double, 256>, 4> bins{};
  std::array<double, 4> below{}, above{}, weight{};
  std::uint64_t samples{}, raster_pixels{};
  bool approximate{};
  std::optional<std::array<double, 2>> analysis_range;
  std::shared_ptr<const ColorAnalysisResult> color;
};
struct HistogramSnapshot final {
  HistogramStatus status{HistogramStatus::pending};
  std::shared_ptr<const HistogramResult> result;
};
struct HistogramWork final {
  std::uint64_t entry{}, ticket{}, input_generation{};
  HistogramRequest request;
};
// Framework-free, process-wide admission and immutable result sharing. There are
// no retained pixel buffers, renderer handles, widget callbacks or worker waits.
class HistogramService final {
 public:
  using Clock = std::chrono::steady_clock;
  static HistogramService& instance();
  std::uint64_t subscribe(const HistogramRequest&);
  void unsubscribe(std::uint64_t);
  void invalidate(std::uint64_t subscription, std::uint64_t revision);
  HistogramSnapshot snapshot(std::uint64_t) const;
  std::vector<HistogramWork> requests(std::uint64_t session, const core::Uuid& owner) const;
  // Resolving an unchanged input is free, including during current-stage edits.
  std::optional<HistogramWork> resolve(const HistogramWork&, std::uint64_t input_generation,
                                       Clock::time_point now = Clock::now());
  void complete(const HistogramWork&, std::shared_ptr<const HistogramResult>);
  void unavailable(const HistogramWork&);
  void finish_frame(std::uint64_t session, const std::vector<std::uint64_t>& seen);
  bool needs_render(std::uint64_t session) const;
  // Any histogram is on screen: it reads FX stage inputs, so it needs fully evaluated scenes.
  bool watching() const;
  std::size_t in_flight() const;
 private:
  struct Entry {
    std::uint64_t id{}, generation{}, revision{}, sequence{};
    HistogramRequest request;
    std::size_t users{};
    bool unresolved{true};
    HistogramStatus status{HistogramStatus::pending};
    Clock::time_point last_started{};
    std::shared_ptr<const HistogramResult> result{};
  };
  struct Subscription { std::uint64_t id{}, entry{}; };
  mutable std::mutex mutex_;
  std::vector<Entry> entries_;
  std::vector<Subscription> subscriptions_;
  std::vector<HistogramWork> running_;
  std::vector<std::uint64_t> pending_; // At most two, latest demand per source.
  std::uint64_t sequence_{};
};
} // namespace vecto::application
