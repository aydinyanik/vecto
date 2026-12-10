#pragma once
#include "vecto/application/output.hpp"
#include "vecto/core/animation_value.hpp"
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

namespace vecto::application {
// API-001 isolated preview worker. The editor-side capture crosses the process
// boundary as bounded bytes: document intent, pinned still images and accepted
// fonts. The worker never resolves sources through mutable files.
inline constexpr std::size_t kPreviewWorkerMemoryLimit = 1024ULL * 1024 * 1024;
inline constexpr std::uint32_t kPreviewMaxEdge = 4096;
inline constexpr std::size_t kPreviewPngLimit = 32ULL * 1024 * 1024;

struct PreviewTarget final {
  core::Uuid owner;
  std::string property;
};
struct PreviewValue final {
  core::Uuid owner;
  std::string property;
  std::optional<core::AnimationValue> value;
};
struct PreviewRequest final {
  OutputSnapshot capture;
  std::vector<PreviewTarget> targets;
};
struct PreviewResult final {
  std::uint32_t width{}, height{};
  std::vector<std::uint8_t> png;
  std::vector<PreviewValue> values;
  // Kernel-accounted worker peak: Linux cgroup memory.peak or Windows Job-object
  // committed memory. GPU allocations use the separate tracked renderer ledger.
  std::size_t worker_peak_bytes{};
};

// Write all / read exactly; adapters throw on failure or cancellation.
using PreviewSink = std::function<void(std::span<const std::uint8_t>)>;
using PreviewSource = std::function<void(std::span<std::uint8_t>)>;

// Throws before writing when the capture holds sources that cannot cross the boundary.
void validate_preview_transfer(const OutputSnapshot&);
void write_preview_request(const PreviewSink&, const OutputSnapshot&, std::span<const PreviewTarget>);
[[nodiscard]] PreviewRequest read_preview_request(const PreviewSource&);
void write_preview_result(const PreviewSink&, const PreviewResult&);
void write_preview_failure(const PreviewSink&, bool limit, std::string_view message);
// Rethrows a worker failure; a limit failure becomes core::ResourceLimit.
[[nodiscard]] PreviewResult read_preview_result(const PreviewSource&, std::span<const PreviewTarget>);

// One preview in a fresh worker process under a hard whole-process memory cap.
// Throws core::ResourceLimit when this system cannot enforce the cap or the worker
// exceeds it. Cancellation kills only this worker.
[[nodiscard]] PreviewResult run_preview_worker(const OutputSnapshot&, std::span<const PreviewTarget>,
    std::stop_token, std::size_t memory_limit = kPreviewWorkerMemoryLimit);
} // namespace vecto::application
