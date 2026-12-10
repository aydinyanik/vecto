#include "feature_matcher_worker.hpp"
#include "depth_ai_process.hpp"
#include "depth_ai_protocol.hpp"
#include "vecto/core/feature_matcher.hpp"
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <mutex>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace vecto::application {
namespace {
// ALIKED + LightGlue in vecto-depth-worker --aliked; both model sessions stay open across requests.
class WorkerFeatureMatcher final : public core::FeatureMatcher {
 public:
  WorkerFeatureMatcher(const std::vector<std::filesystem::path>& arguments, bool gpu)
      : process_(arguments), device_(gpu ? "GPU" : "CPU") {}

  ~WorkerFeatureMatcher() override {
    // Best effort: the process destructor then ends the worker, which may hang on exit.
    try {
      process_.write(std::as_bytes(std::span(&kDepthAiEndTag, 1)));
    } catch (const std::exception&) {
    }
  }

  WorkerFeatureMatcher(const WorkerFeatureMatcher&) = delete;
  WorkerFeatureMatcher& operator=(const WorkerFeatureMatcher&) = delete;

  core::FeatureSet extract(const core::FeatureMatcherFrame& frame, std::uint32_t max_keypoints) override {
    if (frame.width == 0 || frame.height == 0 || frame.width > kFeatureMaxSide || frame.height > kFeatureMaxSide ||
        frame.rgb.size() != std::size_t(frame.width) * frame.height * 3 || max_keypoints == 0 ||
        max_keypoints > kFeatureMaxKeypoints) {
      throw std::invalid_argument("Invalid feature extraction request");
    }
    write_value(kFeatureExtractTag);
    write_value(frame.width);
    write_value(frame.height);
    write_value(max_keypoints);
    process_.write(std::as_bytes(std::span(frame.rgb)));
    await(kFeatureSetTag);
    core::FeatureSet set;
    set.width = frame.width;
    set.height = frame.height;
    const auto count = read_value<std::uint32_t>();
    if (count > max_keypoints) throw std::runtime_error("The depth worker sent invalid data");
    set.positions.resize(std::size_t(count) * 2);
    set.scores.resize(count);
    set.descriptors.resize(std::size_t(count) * core::kFeatureDescriptorSize);
    for (auto* values : {&set.positions, &set.scores, &set.descriptors}) {
      process_.read(std::as_writable_bytes(std::span(*values)));
    }
    return set;
  }

  std::vector<core::FeatureMatch> match(const core::FeatureSet& a, const core::FeatureSet& b) override {
    write_value(kFeatureMatchTag);
    for (const auto* set : {&a, &b}) {
      if (set->positions.size() != 2 * set->size() || set->descriptors.size() != core::kFeatureDescriptorSize * set->size() ||
          set->size() > kFeatureMaxKeypoints) {
        throw std::invalid_argument("Invalid feature set");
      }
      write_value(set->width);
      write_value(set->height);
      write_value(std::uint32_t(set->size()));
      process_.write(std::as_bytes(std::span(set->positions)));
      process_.write(std::as_bytes(std::span(set->descriptors)));
    }
    await(kFeatureMatchesTag);
    const auto count = read_value<std::uint32_t>();
    if (count > a.size()) throw std::runtime_error("The depth worker sent invalid data");
    // Each match: uint32 index in A, uint32 index in B, float32 score; read in one block.
    std::vector<std::uint32_t> words(std::size_t(count) * 3);
    process_.read(std::as_writable_bytes(std::span(words)));
    std::vector<core::FeatureMatch> matches(count);
    for (std::size_t i = 0; i < matches.size(); ++i) {
      auto& match = matches[i];
      match.first = words[3 * i];
      match.second = words[3 * i + 1];
      std::memcpy(&match.score, &words[3 * i + 2], sizeof(float));
      if (match.first >= a.size() || match.second >= b.size()) throw std::runtime_error("The depth worker sent invalid data");
    }
    return matches;
  }

  std::string device() const override {
    std::lock_guard lock(mutex_);
    return device_;
  }

  void cancel() noexcept override {
    process_.terminate();
  }

 private:
  template <typename T>
  void write_value(const T& value) {
    process_.write(std::as_bytes(std::span(&value, 1)));
  }

  template <typename T>
  T read_value() {
    T value{};
    process_.read(std::as_writable_bytes(std::span(&value, 1)));
    return value;
  }

  // Reads device notices until the expected result tag.
  void await(std::uint8_t expected) {
    for (;;) {
      const auto tag = read_value<std::uint8_t>();
      if (tag == expected) return;
      if (tag == kDepthAiDeviceTag) {
        auto text = read_depth_ai_text(process_);
        std::lock_guard lock(mutex_);
        device_ = std::move(text);
      } else if (tag == kDepthAiErrorTag) {
        throw std::runtime_error(read_depth_ai_text(process_));
      } else {
        throw std::runtime_error("The depth worker sent invalid data");
      }
    }
  }

  DepthAiProcess process_;
  mutable std::mutex mutex_;
  std::string device_;
};
}  // namespace

void install_feature_matcher_provider(const std::shared_ptr<const DepthAiInstallation>& shared) {
  const auto ready = [shared] {
    return !shared->feature_matcher_models.empty() && (!shared->multi_view_runtime.empty() || !shared->runtime.empty());
  };
  core::FeatureMatcherProvider provider;
  provider.installed = ready;
  provider.start = [shared, ready]() -> std::unique_ptr<core::FeatureMatcher> {
    if (!ready()) return nullptr;
    // Several installed: the first by id. LightGlue needs well under 1 GB of GPU memory.
    const auto& model = shared->feature_matcher_models.begin()->second;
    std::vector<std::filesystem::path> arguments{"--aliked", model.extractor, "--lightglue", model.matcher};
    // DirectML on Windows; elsewhere WebGPU when its plugin is installed; else the CPU.
    if (!shared->multi_view_runtime.empty()) {
      arguments.insert(arguments.end(), {"--runtime", shared->multi_view_runtime, "--provider", "dml"});
      return std::make_unique<WorkerFeatureMatcher>(arguments, true);
    }
    arguments.insert(arguments.end(), {"--runtime", shared->runtime});
    if (shared->plugin.empty()) {
      arguments.insert(arguments.end(), {"--provider", "cpu"});
      return std::make_unique<WorkerFeatureMatcher>(arguments, false);
    }
    arguments.insert(arguments.end(), {"--provider", "webgpu", "--plugin", shared->plugin});
    return std::make_unique<WorkerFeatureMatcher>(arguments, true);
  };
  core::install_feature_matcher(std::move(provider));
}
} // namespace vecto::application
