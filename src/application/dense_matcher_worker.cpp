#include "dense_matcher_worker.hpp"
#include "depth_ai_process.hpp"
#include "depth_ai_protocol.hpp"
#include "vecto/core/dense_matcher.hpp"
#include "vecto/core/gpu_memory_pressure.hpp"
#include <cstdint>
#include <filesystem>
#include <mutex>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace vecto::application {
namespace {
// RoMa v2 in vecto-depth-worker --roma; the model session stays open across pairs.
class WorkerDenseMatcher final : public core::DenseMatcher {
 public:
  WorkerDenseMatcher(const std::vector<std::filesystem::path>& arguments, bool gpu)
      : process_(arguments), device_(gpu ? "GPU" : "CPU") {}

  ~WorkerDenseMatcher() override {
    // Best effort: the process destructor then ends the worker, which may hang on exit.
    try {
      process_.write(std::as_bytes(std::span(&kDepthAiEndTag, 1)));
    } catch (const std::exception&) {
    }
  }

  WorkerDenseMatcher(const WorkerDenseMatcher&) = delete;
  WorkerDenseMatcher& operator=(const WorkerDenseMatcher&) = delete;

  core::DenseMatchField match(const core::DenseMatcherFrame& a, const core::DenseMatcherFrame& b) override {
    if (a.rgb.size() != kRomaFrameBytes || b.rgb.size() != kRomaFrameBytes) {
      throw std::invalid_argument("Dense matcher frames must be at the model's input size");
    }
    process_.write(std::as_bytes(std::span(&kRomaPairTag, 1)));
    process_.write(std::as_bytes(std::span(a.rgb)));
    process_.write(std::as_bytes(std::span(b.rgb)));
    for (;;) {
      std::uint8_t tag{};
      process_.read(std::as_writable_bytes(std::span(&tag, 1)));
      switch (tag) {
        case kRomaResultTag:
          return read_result();
        case kDepthAiDeviceTag: {
          auto text = read_depth_ai_text(process_);
          std::lock_guard lock(mutex_);
          device_ = std::move(text);
          break;
        }
        case kDepthAiErrorTag:
          throw std::runtime_error(read_depth_ai_text(process_));
        default:
          throw std::runtime_error("The depth worker sent invalid data");
      }
    }
  }

  std::string device() const override {
    std::lock_guard lock(mutex_);
    return device_;
  }

  void cancel() noexcept override {
    process_.terminate();
  }

 private:
  core::DenseMatchField read_result() {
    constexpr auto cells = core::kDenseMatcherCells;
    core::DenseMatchField field;
    field.warp_ab.resize(cells * 2);
    field.warp_ba.resize(cells * 2);
    field.overlap_ab.resize(cells);
    field.precision_ab.resize(cells * 3);
    for (auto* values : {&field.warp_ab, &field.warp_ba, &field.overlap_ab, &field.precision_ab}) {
      process_.read(std::as_writable_bytes(std::span(*values)));
    }
    return field;
  }

  DepthAiProcess process_;
  mutable std::mutex mutex_;
  std::string device_;
};

// RoMa v2 at 640 x 640 (measured 2026-11-29 on DirectML): about 8.8 GB of GPU memory with DirectML's
// graph fusion, 4.8 GB without it at twice the time. With less free memory the CPU is slower than the
// GPU but far faster than a GPU paging to system memory.
constexpr std::uint64_t kFusedGpuBytes = std::uint64_t(10) << 30;
constexpr std::uint64_t kUnfusedGpuBytes = std::uint64_t(6) << 30;

enum class GpuChoice { fused, unfused, none };

GpuChoice gpu_choice() {
  const auto status = core::GpuMemoryPressure::instance().status();
  if (!status.known || status.free >= kFusedGpuBytes) return GpuChoice::fused;
  return status.free >= kUnfusedGpuBytes ? GpuChoice::unfused : GpuChoice::none;
}
}  // namespace

void install_dense_matcher_provider(const std::shared_ptr<const DepthAiInstallation>& shared) {
  const auto ready = [shared] {
    return !shared->dense_matcher_models.empty() && (!shared->multi_view_runtime.empty() || !shared->runtime.empty());
  };
  core::DenseMatcherProvider provider;
  provider.installed = ready;
  provider.start = [shared, ready]() -> std::unique_ptr<core::DenseMatcher> {
    if (!ready()) return nullptr;
    // Several installed: the first by id.
    std::vector<std::filesystem::path> arguments{"--roma", shared->dense_matcher_models.begin()->second};
    const auto gpu = gpu_choice();
    // DirectML on Windows (exact); elsewhere WebGPU, which needs the fused amount; else the CPU.
    if (!shared->multi_view_runtime.empty()) {
      arguments.insert(arguments.end(), {"--runtime", shared->multi_view_runtime});
      if (gpu == GpuChoice::none) {
        arguments.insert(arguments.end(), {"--provider", "cpu"});
        return std::make_unique<WorkerDenseMatcher>(arguments, false);
      }
      arguments.insert(arguments.end(), {"--provider", "dml"});
      if (gpu == GpuChoice::unfused) arguments.emplace_back("--no-fusion");
      return std::make_unique<WorkerDenseMatcher>(arguments, true);
    }
    arguments.insert(arguments.end(), {"--runtime", shared->runtime});
    if (shared->plugin.empty() || gpu != GpuChoice::fused) {
      arguments.insert(arguments.end(), {"--provider", "cpu"});
      return std::make_unique<WorkerDenseMatcher>(arguments, false);
    }
    arguments.insert(arguments.end(), {"--provider", "webgpu", "--plugin", shared->plugin});
    return std::make_unique<WorkerDenseMatcher>(arguments, true);
  };
  core::install_dense_matcher(std::move(provider));
}
} // namespace vecto::application
