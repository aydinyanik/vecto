#include "depth_ai_estimator.hpp"
#include "dense_matcher_worker.hpp"
#include "feature_matcher_worker.hpp"
#include "depth_ai_process.hpp"
#include "depth_ai_protocol.hpp"
#include "vecto/core/depth_ai_analysis.hpp"
#include "vecto/core/depth_ai_field.hpp"
#include "vecto/core/gpu_memory_pressure.hpp"
#include "vecto/core/multi_view_depth.hpp"
#include "../document/serialization_json_value.hpp"
#include "vecto/core/document_algorithms.hpp"
#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstring>
#include <limits>
#include <map>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <span>
#include <sstream>
#include <string>
#include <string_view>
#include <stdexcept>
#include <utility>
#include <vector>

namespace vecto::application {
std::string read_depth_ai_text(DepthAiProcess& process) {
  std::uint32_t size{};
  process.read(std::as_writable_bytes(std::span(&size, 1)));
  if (size > kDepthAiMaxTextBytes) throw std::runtime_error("The depth worker sent invalid data");
  std::string text(size, '\0');
  process.read(std::as_writable_bytes(std::span(text.data(), text.size())));
  return text;
}

namespace {
using core::is_finite;
#include "../document/serialization_json.hpp"

class WorkerEstimator final : public core::DepthAiEstimator {
 public:
  explicit WorkerEstimator(const std::vector<std::filesystem::path>& arguments) : process_(arguments) {}

  void push(std::span<const std::uint8_t> rgb) override {
    if (rgb.size() != kDepthAiFrameBytes) throw std::invalid_argument("Depth frame size");
    process_.write(std::as_bytes(std::span(&kDepthAiFrameTag, 1)));
    process_.write(std::as_bytes(rgb));
  }

  void finish() override {
    process_.write(std::as_bytes(std::span(&kDepthAiEndTag, 1)));
  }

  bool next(std::span<float> depth) override {
    if (depth.size_bytes() != kDepthAiDepthBytes) throw std::invalid_argument("Depth frame size");
    for (;;) {
      std::uint8_t tag{};
      process_.read(std::as_writable_bytes(std::span(&tag, 1)));
      switch (tag) {
        case kDepthAiDepthTag:
          process_.read(std::as_writable_bytes(depth));
          return true;
        case kDepthAiDoneTag:
          return false;
        case kDepthAiDeviceTag: {
          auto text = read_text();
          std::lock_guard lock(mutex_);
          device_ = std::move(text);
          break;
        }
        case kDepthAiErrorTag:
          throw std::runtime_error(read_text());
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
  std::string read_text() {
    return read_depth_ai_text(process_);
  }

  DepthAiProcess process_;
  mutable std::mutex mutex_;
  std::string device_;
};

// VGGT in vecto-depth-worker --vggt; the model session stays open across windows.
class MultiViewWorkerEstimator final : public core::MultiViewDepthEstimator {
 public:
  MultiViewWorkerEstimator(const std::vector<std::filesystem::path>& arguments, std::size_t gpu_window, bool gpu)
      : process_(arguments), gpu_window_(gpu_window), window_(gpu ? gpu_window : kCpuWindow), device_(gpu ? "GPU" : "CPU") {}

  ~MultiViewWorkerEstimator() override {
    // Best effort: the process destructor then ends the worker, which may hang on exit.
    try {
      process_.write(std::as_bytes(std::span(&kDepthAiEndTag, 1)));
    } catch (const std::exception&) {
    }
  }

  MultiViewWorkerEstimator(const MultiViewWorkerEstimator&) = delete;
  MultiViewWorkerEstimator& operator=(const MultiViewWorkerEstimator&) = delete;

  std::size_t max_window() const noexcept override { return window_.load(); }

  std::vector<core::MultiViewDepthResult> estimate(std::span<const core::MultiViewDepthFrame> frames) override {
    if (frames.empty()) return {};
    if (frames.size() > kVggtMaxWindow) throw std::invalid_argument("Too many frames for one multi-view depth window");
    const auto width = frames.front().width;
    const auto height = frames.front().height;
    const std::size_t pixels = std::size_t(width) * height;
    if (std::max(width, height) != core::kMultiViewDepthSide || std::min(width, height) == 0) {
      throw std::invalid_argument("Multi-view depth frames must be at the model's input size");
    }
    for (const auto& frame : frames) {
      if (frame.width != width || frame.height != height || frame.rgb.size() != pixels * 3) {
        throw std::invalid_argument("Multi-view depth frames must share one input size");
      }
    }
    const std::array<std::uint32_t, 3> header{std::uint32_t(frames.size()), width, height};
    process_.write(std::as_bytes(std::span(&kVggtWindowTag, 1)));
    process_.write(std::as_bytes(std::span(header)));
    for (const auto& frame : frames) process_.write(std::as_bytes(std::span(frame.rgb)));

    std::vector<core::MultiViewDepthResult> results;
    results.reserve(frames.size());
    for (;;) {
      std::uint8_t tag{};
      process_.read(std::as_writable_bytes(std::span(&tag, 1)));
      switch (tag) {
        case kVggtResultTag:
          if (results.size() == frames.size()) throw std::runtime_error("The depth worker sent invalid data");
          read_result(results.emplace_back(), width, height);
          break;
        case kDepthAiDoneTag:
          if (results.size() != frames.size()) throw std::runtime_error("The depth worker sent invalid data");
          return results;
        case kDepthAiDeviceTag: {
          auto text = read_depth_ai_text(process_);
          window_ = text == "GPU" ? gpu_window_ : kCpuWindow;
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
  static constexpr std::size_t kCpuWindow = 4;

  void read_result(core::MultiViewDepthResult& result, std::uint32_t width, std::uint32_t height) {
    std::array<double, kVggtCameraValues> camera{};
    process_.read(std::as_writable_bytes(std::span(camera)));
    result.width = width;
    result.height = height;
    result.depth.resize(std::size_t(width) * height);
    result.confidence.resize(result.depth.size());
    process_.read(std::as_writable_bytes(std::span(result.depth)));
    process_.read(std::as_writable_bytes(std::span(result.confidence)));
    std::copy_n(camera.begin(), 9, result.rotation.begin());
    std::copy_n(camera.begin() + 9, 3, result.translation.begin());
    result.focal = camera[12];
  }

  DepthAiProcess process_;
  std::size_t gpu_window_;
  std::atomic<std::size_t> window_;
  mutable std::mutex mutex_;
  std::string device_;
};

// DirectML on Windows (exact); elsewhere WebGPU, which loses precision on this model beyond 4
// frames; the CPU when no GPU provider is installed. Windows of 4 frames on every device: the
// community export's attention needs about 8.6 GB of GPU memory at 4 frames, 19.7 GB at 6 and the
// whole 24 GB card at 8 (measured 2026-11-29), which pages to system memory beside a running Vecto.
constexpr std::size_t kMultiViewWindow = 4;
// Free GPU memory a window needs (4 frames' peak plus headroom); with less the model runs on the CPU,
// which is slower than the GPU but far faster than a GPU paging to system memory.
constexpr std::uint64_t kMultiViewGpuBytes = std::uint64_t(10) << 30;

bool multi_view_gpu_memory() {
  const auto status = core::GpuMemoryPressure::instance().status();
  return !status.known || status.free >= kMultiViewGpuBytes;
}

void install_multi_view_depth_provider(const std::shared_ptr<const DepthAiInstallation>& shared) {
  const auto ready = [shared] {
    return !shared->multi_view_models.empty() && (!shared->multi_view_runtime.empty() || !shared->runtime.empty());
  };
  core::MultiViewDepthProvider provider;
  provider.installed = ready;
  provider.start = [shared, ready]() -> std::unique_ptr<core::MultiViewDepthEstimator> {
    if (!ready()) return nullptr;
    // Several installed: the first by id.
    std::vector<std::filesystem::path> arguments{"--vggt", shared->multi_view_models.begin()->second};
    const bool gpu = multi_view_gpu_memory();
    if (!shared->multi_view_runtime.empty()) {
      arguments.insert(arguments.end(), {"--runtime", shared->multi_view_runtime, "--provider", gpu ? "dml" : "cpu"});
      return std::make_unique<MultiViewWorkerEstimator>(arguments, kMultiViewWindow, gpu);
    }
    arguments.insert(arguments.end(), {"--runtime", shared->runtime});
    if (shared->plugin.empty() || !gpu) {
      arguments.insert(arguments.end(), {"--provider", "cpu"});
      return std::make_unique<MultiViewWorkerEstimator>(arguments, kMultiViewWindow, false);
    }
    arguments.insert(arguments.end(), {"--provider", "webgpu", "--plugin", shared->plugin});
    return std::make_unique<MultiViewWorkerEstimator>(arguments, kMultiViewWindow, true);
  };
  core::install_multi_view_depth(std::move(provider));
}

// One *.onnx besides an encoder/head pair: a multi-view depth model folder.
std::filesystem::path multi_view_model_file(const std::filesystem::path& folder) {
  std::error_code error;
  std::filesystem::path found;
  for (std::filesystem::directory_iterator entry(folder, error), end; !error && entry != end; entry.increment(error)) {
    const auto name = entry->path().filename();
    if (name.extension() != ".onnx" || name == "encoder.onnx" || name == "head.onnx") continue;
    if (!found.empty()) return {};
    found = entry->path();
  }
  return found;
}

constexpr std::string_view kDenseMatcherFamily = "roma";

// The "family" of a model folder's install receipt; empty when unreadable.
std::string receipt_family(const std::filesystem::path& folder) {
  std::ifstream file(folder / "installed.json", std::ios::binary);
  std::ostringstream text;
  text << file.rdbuf();
  core::Json receipt;
  std::string error;
  if (!file || !JsonParser(text.str()).parse(receipt, error)) return {};
  const auto* family = receipt.member("family");
  return family && family->kind == core::Json::Kind::string ? family->string : std::string{};
}
} // namespace

void configure_depth_ai(DepthAiInstallation installation) {
  const auto shared = std::make_shared<const DepthAiInstallation>(std::move(installation));
  core::DepthAiEstimatorProvider provider;
  provider.installed = [shared](const std::string& model) {
    return !shared->runtime.empty() && shared->models.contains(model);
  };
  provider.start = [shared](const std::string& model, bool gpu) -> std::unique_ptr<core::DepthAiEstimator> {
    const auto found = shared->models.find(model);
    if (shared->runtime.empty() || found == shared->models.end()) return nullptr;
    std::vector<std::filesystem::path> arguments{
        "--runtime", shared->runtime, "--encoder", found->second.encoder, "--head", found->second.head};
    if (gpu && !shared->plugin.empty()) {
      arguments.emplace_back("--plugin");
      arguments.push_back(shared->plugin);
    }
    return std::make_unique<WorkerEstimator>(arguments);
  };
  core::install_depth_ai_estimator(std::move(provider));
  install_multi_view_depth_provider(shared);
  install_dense_matcher_provider(shared);
  install_feature_matcher_provider(shared);
}

std::optional<DepthAiRuntimeLayout> depth_ai_runtime_layout() noexcept {
#if defined(_WIN32) && (defined(_M_X64) || defined(__x86_64__))
  return DepthAiRuntimeLayout{"depth-runtime-1.31.1", "onnxruntime.dll", "onnxruntime_providers_webgpu.dll"};
#elif defined(__APPLE__) && defined(__aarch64__)
  return DepthAiRuntimeLayout{"depth-runtime-1.31.1", "libonnxruntime.1.31.1.dylib",
                              "libonnxruntime_providers_webgpu.dylib"};
#elif defined(__linux__) && defined(__x86_64__)
  return DepthAiRuntimeLayout{"depth-runtime-1.31.1", "libonnxruntime.so.1.31.1",
                              "libonnxruntime_providers_webgpu.so"};
#else
  return std::nullopt;
#endif
}

DepthAiInstallation scan_depth_ai_installation(const std::filesystem::path& storage) {
  DepthAiInstallation installation;
  std::error_code error;
#if defined(_WIN32) && (defined(_M_X64) || defined(__x86_64__))
  const auto dml = storage / kMultiViewDmlRuntimeFolder / kMultiViewDmlRuntimeLibrary;
  if (std::filesystem::exists(dml, error)) installation.multi_view_runtime = dml;
#endif
  if (const auto layout = depth_ai_runtime_layout()) {
    const auto runtime = storage / layout->folder / layout->library;
    const auto plugin = storage / layout->folder / layout->plugin;
    if (std::filesystem::exists(runtime, error) && std::filesystem::exists(plugin, error)) {
      installation.runtime = runtime;
      installation.plugin = plugin;
    }
  }
  for (std::filesystem::directory_iterator entry(storage / "depth-models", error), end; !error && entry != end;
       entry.increment(error)) {
    const auto id = entry->path().filename().string();
    if (!entry->is_directory(error) || !core::valid_depth_ai_model_id(id) ||
        !std::filesystem::exists(entry->path() / "installed.json", error))
      continue;
    // Storyboard voices (Kokoro) are not an analysis model; their single .onnx is not a multi-view model.
    if (receipt_family(entry->path()) == "kokoro") continue;
    if (std::filesystem::exists(entry->path() / "extractor.onnx", error) &&
        std::filesystem::exists(entry->path() / "matcher.onnx", error)) {
      installation.feature_matcher_models.emplace(
          id, DepthAiInstallation::FeatureMatcherModel{entry->path() / "extractor.onnx", entry->path() / "matcher.onnx"});
    } else if (std::filesystem::exists(entry->path() / "encoder.onnx", error)) {
      if (!installation.runtime.empty()) {
        installation.models.emplace(id, DepthAiInstalledModel{entry->path() / "encoder.onnx", entry->path() / "head.onnx"});
      }
    } else if (auto model = multi_view_model_file(entry->path()); !model.empty()) {
      auto& models = receipt_family(entry->path()) == kDenseMatcherFamily ? installation.dense_matcher_models
                                                                         : installation.multi_view_models;
      models.emplace(id, std::move(model));
    }
  }
  return installation;
}
} // namespace vecto::application
