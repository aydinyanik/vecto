#include "roma_worker.hpp"
#include "depth_ai_protocol.hpp"
#include "depth_ai_worker_io.hpp"
#include "vecto/core/dense_matcher.hpp"
#include <onnxruntime_c_api.h>
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <stdexcept>
#include <string_view>

namespace vecto::application::worker {
namespace {
namespace fs = std::filesystem;

constexpr std::size_t kCells = core::kDenseMatcherCells;
constexpr std::int64_t kSide = core::kDenseMatcherSide;
constexpr std::array<const char*, 2> kInputNames{"image_a", "image_b"};
constexpr std::array<const char*, 4> kOutputNames{"warp_ab", "warp_ba", "overlap_ab", "precision_ab"};
constexpr std::array<std::size_t, 4> kOutputChannels{2, 2, 1, 3};

enum class Provider { dml, webgpu, cpu };

struct Arguments final {
  fs::path model, runtime, plugin;
  Provider provider{Provider::cpu};
  bool graph_fusion{true};
};

Arguments parse(const std::vector<fs::path>& values) {
  Arguments arguments;
  for (std::size_t i = 1; i < values.size(); ++i) {
    const auto& name = values[i];
    if (name == "--no-fusion") {
      arguments.graph_fusion = false;
      continue;
    }
    if (i + 1 >= values.size()) break;
    const auto& value = values[++i];
    if (name == "--roma") {
      arguments.model = value;
    } else if (name == "--runtime") {
      arguments.runtime = value;
    } else if (name == "--plugin") {
      arguments.plugin = value;
    } else if (name == "--provider") {
      if (value == "dml") arguments.provider = Provider::dml;
      else if (value == "webgpu") arguments.provider = Provider::webgpu;
      else if (value == "cpu") arguments.provider = Provider::cpu;
      else throw std::invalid_argument("Unknown dense matcher provider");
    }
  }
  if (arguments.model.empty() || arguments.runtime.empty()) {
    throw std::invalid_argument("Missing dense matcher worker arguments");
  }
  if (arguments.provider == Provider::webgpu && arguments.plugin.empty()) {
    throw std::invalid_argument("The WebGPU provider needs its plugin");
  }
  return arguments;
}

// Two frames as the model's planar [1, 3, side, side] inputs in [0, 1].
using Inputs = std::array<std::vector<float>, 2>;
// warp_ab, warp_ba, overlap_ab, precision_ab.
using Outputs = std::array<std::vector<float>, 4>;

class RomaModel final {
 public:
  RomaModel(const OrtApi* api, const Arguments& arguments) : api_(api), arguments_(arguments) {
    check(api_, api_->CreateEnv(ORT_LOGGING_LEVEL_FATAL, "Vecto dense matcher", &env_));
    check(api_, api_->CreateCpuMemoryInfo(OrtArenaAllocator, OrtMemTypeDefault, &memory_));
    if (arguments_.provider != Provider::cpu) {
      try {
        open_gpu();
      } catch (const std::exception&) {
        close_session();
      }
    }
    if (!session_) open_cpu();
  }

  ~RomaModel() {
    close_session();
    if (memory_) api_->ReleaseMemoryInfo(memory_);
    if (env_) api_->ReleaseEnv(env_);
  }

  RomaModel(const RomaModel&) = delete;
  RomaModel& operator=(const RomaModel&) = delete;

  [[nodiscard]] std::string_view device() const noexcept { return gpu_ ? "GPU" : "CPU"; }

  [[nodiscard]] Outputs run(Inputs& inputs) {
    try {
      return run_on_device(inputs);
    } catch (const std::exception&) {
      if (!gpu_) throw;
    }
    // Commonly too little GPU memory: the same pair runs again on the CPU.
    close_session();
    open_cpu();
    write_text(kDepthAiDeviceTag, device());
    return run_on_device(inputs);
  }

 private:
  using OptionsOwner = std::unique_ptr<OrtSessionOptions, decltype(OrtApi::ReleaseSessionOptions)>;

  OptionsOwner new_options() const {
    OrtSessionOptions* options{};
    check(api_, api_->CreateSessionOptions(&options));
    return OptionsOwner(options, api_->ReleaseSessionOptions);
  }

  void open_gpu() {
    const auto options = new_options();
    if (arguments_.provider == Provider::dml) {
      if (!arguments_.graph_fusion) {
        check(api_, api_->AddSessionConfigEntry(options.get(), "ep.dml.disable_graph_fusion", "1"));
      }
      append_directml_provider(api_, options.get());
    } else {
      append_webgpu_provider(api_, env_, options.get(), arguments_.plugin);
    }
    check(api_, api_->CreateSession(env_, arguments_.model.c_str(), options.get(), &session_));
    gpu_ = true;
  }

  void open_cpu() {
    const auto options = new_options();
    configure_cpu_threads(api_, options.get());
    check(api_, api_->CreateSession(env_, arguments_.model.c_str(), options.get(), &session_));
    gpu_ = false;
  }

  void close_session() noexcept {
    if (session_) api_->ReleaseSession(session_);
    session_ = nullptr;
  }

  [[nodiscard]] Outputs run_on_device(Inputs& inputs) {
    const std::array<std::int64_t, 4> shape{1, 3, kSide, kSide};
    std::array<OwnedValue, 2> values{OwnedValue(api_), OwnedValue(api_)};
    std::array<const OrtValue*, 2> raw_inputs{};
    for (std::size_t i = 0; i < inputs.size(); ++i) {
      check(api_, api_->CreateTensorWithDataAsOrtValue(memory_, inputs[i].data(), inputs[i].size() * sizeof(float),
                                                       shape.data(), shape.size(), ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT,
                                                       &values[i].value));
      raw_inputs[i] = values[i].value;
    }
    std::array<OrtValue*, 4> raw{};
    check(api_, api_->Run(session_, nullptr, kInputNames.data(), raw_inputs.data(), raw_inputs.size(),
                          kOutputNames.data(), kOutputNames.size(), raw.data()));
    std::array<OwnedValue, 4> outputs{OwnedValue(api_), OwnedValue(api_), OwnedValue(api_), OwnedValue(api_)};
    for (std::size_t i = 0; i < raw.size(); ++i) outputs[i].value = raw[i];
    Outputs result;
    for (std::size_t i = 0; i < result.size(); ++i) {
      result[i] = tensor_floats(api_, outputs[i].value, kCells * kOutputChannels[i]);
    }
    return result;
  }

  const OrtApi* api_;
  Arguments arguments_;
  OrtEnv* env_{};
  OrtMemoryInfo* memory_{};
  OrtSession* session_{};
  bool gpu_{};
};

// Reads frames A and B into planar inputs. False once Vecto closed the connection.
bool read_pair(Inputs& inputs, std::vector<std::uint8_t>& rgb) {
  for (auto& planes : inputs) {
    if (!read_bytes(rgb.data(), rgb.size())) return false;
    planes.resize(3 * kCells);
    for (std::size_t cell = 0; cell < kCells; ++cell) {
      for (std::size_t channel = 0; channel < 3; ++channel) {
        planes[channel * kCells + cell] = float(rgb[cell * 3 + channel]) / 255.F;
      }
    }
  }
  return true;
}

void send_result(const Outputs& outputs) {
  write_tag(kRomaResultTag);
  for (const auto& values : outputs) write_bytes(values.data(), values.size() * sizeof(float));
  flush();
}
}  // namespace

void run_roma(const std::vector<fs::path>& values) {
  const auto arguments = parse(values);
  std::uint32_t api_version = ORT_API_VERSION;
  if (arguments.provider == Provider::dml) {
    preload_directml(arguments.runtime);
    api_version = kDirectMlApiVersion;
  }
  const Library library(arguments.runtime, api_version);
  RomaModel model(library.api(), arguments);
  write_text(kDepthAiDeviceTag, model.device());
  Inputs inputs;
  std::vector<std::uint8_t> rgb(kRomaFrameBytes);
  for (;;) {
    std::uint8_t tag{};
    if (!read_bytes(&tag, 1)) return;  // Vecto cancelled the job or closed.
    if (tag == kDepthAiEndTag) return;
    if (tag != kRomaPairTag) throw std::runtime_error("Invalid dense matcher request");
    if (!read_pair(inputs, rgb)) return;
    send_result(model.run(inputs));
  }
}
}  // namespace vecto::application::worker
