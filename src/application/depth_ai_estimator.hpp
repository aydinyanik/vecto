#pragma once
// Connects the core Depth (AI) analysis to vecto-depth-worker.
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>

namespace vecto::application {
struct DepthAiInstalledModel final {
  std::filesystem::path encoder, head;
};
struct DepthAiInstallation final {
  std::filesystem::path runtime;  // ONNX Runtime library; empty when not installed.
  std::filesystem::path plugin;   // GPU provider library; empty runs on the CPU.
  std::map<std::string, DepthAiInstalledModel> models;
  // Multi-view depth (VGGT): model id -> its .onnx, and on Windows the DirectML runtime
  // library it runs with (empty elsewhere or when not installed).
  std::map<std::string, std::filesystem::path> multi_view_models;
  std::filesystem::path multi_view_runtime;
  // Dense matchers (RoMa v2): model id -> its .onnx. They run with the same runtimes as VGGT.
  std::map<std::string, std::filesystem::path> dense_matcher_models;
  // Feature matchers (ALIKED + LightGlue): model id -> its extractor.onnx and matcher.onnx. Same runtimes.
  struct FeatureMatcherModel final {
    std::filesystem::path extractor, matcher;
  };
  std::map<std::string, FeatureMatcherModel> feature_matcher_models;
};
// Publishes what is installed to Depth (AI), multi-view depth and the dense matcher, ending
// analyses that started before the change.
void configure_depth_ai(DepthAiInstallation);

// Where the model manager installs the ONNX runtime inside the model storage.
struct DepthAiRuntimeLayout final {
  std::string_view folder, library, plugin;
};
// The DirectML build of ONNX Runtime that multi-view depth uses on Windows x64.
inline constexpr std::string_view kMultiViewDmlRuntimeFolder = "vggt-runtime-dml-1.24.4";
inline constexpr std::string_view kMultiViewDmlRuntimeLibrary = "onnxruntime.dll";
// Nullopt where no runtime is published for this platform.
[[nodiscard]] std::optional<DepthAiRuntimeLayout> depth_ai_runtime_layout() noexcept;
// What the model manager installed under `storage`: the runtime once both of its
// libraries exist, and every model folder with an install receipt: encoder.onnx/head.onnx
// folders are Depth (AI) models; extractor.onnx/matcher.onnx folders are feature matchers;
// folders with one other .onnx are dense matchers when the receipt's family is "roma", else
// multi-view depth models.
[[nodiscard]] DepthAiInstallation scan_depth_ai_installation(const std::filesystem::path& storage);
} // namespace vecto::application
