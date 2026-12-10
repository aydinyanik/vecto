#pragma once
#include "vecto/application/recording.hpp"
#include <cstdint>
#include <memory>
#include <vector>

struct spa_buffer;
namespace vecto::application {
struct RecordingGpuFormat final {
  std::uint32_t spa_format{};
  std::vector<std::uint64_t> modifiers;
};
class RecordingVulkan final {
 public:
  RecordingVulkan();
  ~RecordingVulkan();
  RecordingVulkan(const RecordingVulkan&) = delete;
  const std::vector<RecordingGpuFormat>& formats() const;
  unsigned planes(std::uint32_t format, std::uint64_t modifier) const;
  bool explicit_sync() const;
  void configure(std::uint32_t format, std::uint64_t modifier, unsigned width,
                 unsigned height, CaptureArea crop);
  // Waits for GPU completion before the producer may reuse its DMA-BUF. No
  // memory is mapped; at most eight encoder surfaces plus one import are live.
  std::shared_ptr<RecordingGpuFrame> convert(const spa_buffer& buffer);
 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};
} // namespace vecto::application
