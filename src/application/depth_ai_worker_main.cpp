// vecto-depth-worker: runs the Depth (AI) model outside the Vecto process, so GPU
// inference libraries never load into the editor, a driver failure cannot take the
// editor down, and all of the model's memory is returned when the job ends.
//
// usage: vecto-depth-worker --runtime <onnxruntime library> --encoder <onnx> --head <onnx>
//                           [--plugin <GPU provider library>]
//        vecto-depth-worker --vggt <onnx> --runtime <library> [--provider dml|webgpu|cpu]
//                           [--plugin <WebGPU provider library>]     (see vggt_worker.hpp)
//        vecto-depth-worker --roma <onnx> --runtime <library> [--provider dml|webgpu|cpu]
//                           [--plugin <WebGPU provider library>] [--no-fusion]  (see roma_worker.hpp)
//        vecto-depth-worker --aliked <onnx> --lightglue <onnx> --runtime <library>
//                           [--provider dml|webgpu|cpu] [--plugin <library>]  (see aliked_worker.hpp)
//        vecto-depth-worker --kokoro <onnx> --runtime <library>              (see kokoro_worker.hpp)
#include "depth_ai_protocol.hpp"
#include "depth_ai_stitcher.hpp"
#include "depth_ai_worker_io.hpp"
#include "aliked_worker.hpp"
#include "kokoro_worker.hpp"
#include "roma_worker.hpp"
#include "vggt_worker.hpp"
#include <onnxruntime_c_api.h>
#include <algorithm>
#include <array>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {
using namespace vecto::application;
using namespace vecto::application::worker;
namespace fs = std::filesystem;

constexpr std::array<const char*, 4> kFeatureNames{"feat1", "feat2", "feat3", "feat4"};
constexpr std::int64_t kTokens = 2405, kTokenWidth = 384;
constexpr std::size_t kFeatureValues = std::size_t(kTokens) * std::size_t(kTokenWidth);

// One encoded frame, kept on the CPU so a window can be retried on another device.
using Features = std::array<std::vector<float>, 4>;

class Model final {
 public:
  Model(const OrtApi* api, fs::path encoder, fs::path head, const fs::path& plugin)
      : api_(api), encoder_path_(std::move(encoder)), head_path_(std::move(head)) {
    check(api_->CreateEnv(ORT_LOGGING_LEVEL_FATAL, "Vecto depth", &env_));
    check(api_->CreateCpuMemoryInfo(OrtArenaAllocator, OrtMemTypeDefault, &memory_));
    if (!plugin.empty()) {
      try {
        open_gpu(plugin);
      } catch (const std::exception&) {
        close_sessions();
      }
    }
    if (!encoder_session_) open_cpu();
  }

  ~Model() {
    close_sessions();
    if (memory_) api_->ReleaseMemoryInfo(memory_);
    if (env_) api_->ReleaseEnv(env_);
  }

  Model(const Model&) = delete;
  Model& operator=(const Model&) = delete;

  [[nodiscard]] std::string_view device() const noexcept { return gpu_ ? "GPU" : "CPU"; }

  [[nodiscard]] Features encode(const std::vector<std::uint8_t>& rgb) {
    return with_fallback<Features>([&] { return encode_on_device(rgb); });
  }

  // Raw depth of one full window.
  [[nodiscard]] std::vector<DepthAiFrame> decode(const std::vector<const Features*>& window) {
    return with_fallback<std::vector<DepthAiFrame>>([&] { return decode_on_device(window); });
  }

 private:
  void check(OrtStatus* status) const {
    worker::check(api_, status);
  }

  template <class Result, class Work>
  Result with_fallback(Work&& work) {
    try {
      return work();
    } catch (const std::exception&) {
      if (!gpu_) throw;
    }
    // Commonly too little GPU memory for the window. Features are on the CPU, so the
    // same work can run again here and the job continues.
    close_sessions();
    open_cpu();
    write_text(kDepthAiDeviceTag, device());
    return work();
  }

  void open_gpu(const fs::path& plugin) {
    OrtSessionOptions* options{};
    check(api_->CreateSessionOptions(&options));
    const std::unique_ptr<OrtSessionOptions, decltype(api_->ReleaseSessionOptions)> owner(options, api_->ReleaseSessionOptions);
    append_webgpu_provider(api_, env_, options, plugin);
    open_sessions(options);
    gpu_ = true;
  }

  void open_cpu() {
    OrtSessionOptions* options{};
    check(api_->CreateSessionOptions(&options));
    const std::unique_ptr<OrtSessionOptions, decltype(api_->ReleaseSessionOptions)> owner(options, api_->ReleaseSessionOptions);
    configure_cpu_threads(api_, options);
    open_sessions(options);
    gpu_ = false;
  }

  void open_sessions(const OrtSessionOptions* options) {
    check(api_->CreateSession(env_, encoder_path_.c_str(), options, &encoder_session_));
    check(api_->CreateSession(env_, head_path_.c_str(), options, &head_session_));
  }

  void close_sessions() noexcept {
    if (head_session_) api_->ReleaseSession(head_session_);
    if (encoder_session_) api_->ReleaseSession(encoder_session_);
    head_session_ = nullptr;
    encoder_session_ = nullptr;
  }

  class Value final {
   public:
    explicit Value(const OrtApi* api) : api_(api) {}
    ~Value() { if (value) api_->ReleaseValue(value); }
    Value(const Value&) = delete;
    Value& operator=(const Value&) = delete;
    Value(Value&& other) noexcept : api_(other.api_), value(std::exchange(other.value, nullptr)) {}
    const OrtApi* api_;
    OrtValue* value{};
  };

  Value tensor(std::vector<float>& data, const std::array<std::int64_t, 3>& shape) const {
    Value value(api_);
    check(api_->CreateTensorWithDataAsOrtValue(memory_, data.data(), data.size() * sizeof(float), shape.data(), shape.size(),
                                               ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT, &value.value));
    return value;
  }

  [[nodiscard]] Features encode_on_device(const std::vector<std::uint8_t>& rgb) {
    constexpr std::array<float, 3> mean{0.485F, 0.456F, 0.406F}, deviation{0.229F, 0.224F, 0.225F};
    std::vector<float> pixels(kDepthAiPixels * 3);
    for (std::size_t channel = 0; channel < 3; ++channel) {
      for (std::size_t i = 0; i < kDepthAiPixels; ++i) {
        pixels[channel * kDepthAiPixels + i] = (float(rgb[i * 3 + channel]) / 255.F - mean[channel]) / deviation[channel];
      }
    }
    const std::array<std::int64_t, 4> shape{1, 3, std::int64_t(vecto::core::kDepthAiInputHeight), std::int64_t(vecto::core::kDepthAiInputWidth)};
    Value input(api_);
    check(api_->CreateTensorWithDataAsOrtValue(memory_, pixels.data(), pixels.size() * sizeof(float), shape.data(), shape.size(),
                                               ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT, &input.value));
    const char* input_name = "pixels";
    std::array<OrtValue*, 4> outputs{};
    check(api_->Run(encoder_session_, nullptr, &input_name, &input.value, 1, kFeatureNames.data(), kFeatureNames.size(), outputs.data()));
    Features features;
    for (std::size_t i = 0; i < outputs.size(); ++i) {
      Value owner(api_);
      owner.value = outputs[i];
      float* data{};
      check(api_->GetTensorMutableData(owner.value, reinterpret_cast<void**>(&data)));
      features[i].assign(data, data + kFeatureValues);
    }
    return features;
  }

  [[nodiscard]] std::vector<DepthAiFrame> decode_on_device(const std::vector<const Features*>& window) {
    std::array<std::vector<float>, 4> joined;
    std::vector<Value> inputs;
    std::array<const OrtValue*, 4> raw_inputs{};
    const std::array<std::int64_t, 3> shape{std::int64_t(window.size()), kTokens, kTokenWidth};
    for (std::size_t i = 0; i < joined.size(); ++i) {
      joined[i].reserve(window.size() * kFeatureValues);
      for (const auto* frame : window) joined[i].insert(joined[i].end(), (*frame)[i].begin(), (*frame)[i].end());
      inputs.push_back(tensor(joined[i], shape));
      raw_inputs[i] = inputs.back().value;
    }
    const char* output_name = "depth";
    Value output(api_);
    check(api_->Run(head_session_, nullptr, kFeatureNames.data(), raw_inputs.data(), raw_inputs.size(), &output_name, 1, &output.value));
    float* data{};
    check(api_->GetTensorMutableData(output.value, reinterpret_cast<void**>(&data)));
    std::vector<DepthAiFrame> frames;
    frames.reserve(window.size());
    for (std::size_t frame = 0; frame < window.size(); ++frame) {
      const float* begin = data + frame * kDepthAiPixels;
      frames.emplace_back(begin, begin + kDepthAiPixels);
    }
    return frames;
  }

  const OrtApi* api_;
  fs::path encoder_path_, head_path_;
  OrtEnv* env_{};
  OrtMemoryInfo* memory_{};
  OrtSession* encoder_session_{};
  OrtSession* head_session_{};
  bool gpu_{};
};

// Plans windows over a stream of unknown length: each window needs 22 new frames and
// starts with key frames of the previous window. The last frame pads the final window.
class Job final {
 public:
  explicit Job(Model& model) : model_(model) {}

  void add_frame(const std::vector<std::uint8_t>& rgb) {
    ++received_;
    pending_.push_back(std::make_shared<const Features>(model_.encode(rgb)));
    if (pending_.size() == frames_for_next_window()) run_window();
  }

  void finish() {
    if (received_ == 0) return;
    const auto last = pending_.empty() ? previous_.back() : pending_.back();
    while (window_start_ < received_) {
      pending_.resize(frames_for_next_window(), last);
      run_window();
    }
    for (auto& frame : stitcher_.finish()) send(frame);
  }

 private:
  [[nodiscard]] std::size_t frames_for_next_window() const noexcept {
    return previous_.empty() ? kDepthAiWindowFrames : kDepthAiStepFrames;
  }

  void run_window() {
    std::vector<std::shared_ptr<const Features>> inputs;
    inputs.reserve(kDepthAiWindowFrames);
    if (!previous_.empty()) {
      for (const auto position : kDepthAiKeyFrames) inputs.push_back(previous_[position]);
    }
    inputs.insert(inputs.end(), pending_.begin(), pending_.end());
    pending_.clear();
    std::vector<const Features*> raw;
    raw.reserve(inputs.size());
    for (const auto& input : inputs) raw.push_back(input.get());
    for (auto& frame : stitcher_.add_window(model_.decode(raw))) send(frame);
    flush();
    previous_ = std::move(inputs);
    window_start_ += kDepthAiStepFrames;
  }

  // Padding repeats the last frame: only real frames leave the worker.
  void send(const DepthAiFrame& frame) {
    if (sent_ >= received_) return;
    ++sent_;
    write_tag(kDepthAiDepthTag);
    write_bytes(frame.data(), kDepthAiDepthBytes);
  }

  Model& model_;
  DepthAiStitcher stitcher_;
  std::vector<std::shared_ptr<const Features>> previous_, pending_;
  std::size_t received_{}, sent_{}, window_start_{};
};

struct Arguments final {
  fs::path runtime, plugin, encoder, head;
};

Arguments parse(const std::vector<fs::path>& values) {
  Arguments arguments;
  for (std::size_t i = 1; i + 1 < values.size(); i += 2) {
    const auto& name = values[i];
    if (name == "--runtime") arguments.runtime = values[i + 1];
    else if (name == "--plugin") arguments.plugin = values[i + 1];
    else if (name == "--encoder") arguments.encoder = values[i + 1];
    else if (name == "--head") arguments.head = values[i + 1];
  }
  if (arguments.runtime.empty() || arguments.encoder.empty() || arguments.head.empty()) {
    throw std::invalid_argument("Missing depth worker arguments");
  }
  return arguments;
}

void run(const Arguments& arguments) {
  const Library library(arguments.runtime);
  Model model(library.api(), arguments.encoder, arguments.head, arguments.plugin);
  write_text(kDepthAiDeviceTag, model.device());
  Job job(model);
  std::vector<std::uint8_t> rgb(kDepthAiFrameBytes);
  for (;;) {
    std::uint8_t tag{};
    if (!read_bytes(&tag, 1)) return;  // Vecto cancelled the job or closed.
    if (tag == kDepthAiEndTag) break;
    if (tag != kDepthAiFrameTag || !read_bytes(rgb.data(), rgb.size())) return;
    job.add_frame(rgb);
  }
  job.finish();
  write_tag(kDepthAiDoneTag);
  flush();
}
} // namespace

int main(int count, char** values) {
  try {
    claim_protocol_streams();
  } catch (const std::exception&) {
    return 2;
  }
  try {
#ifdef _WIN32
    (void)count;
    (void)values;
    const auto arguments = command_line();
#else
    const auto arguments = command_line(count, values);
#endif
    if (std::ranges::find(arguments, fs::path("--vggt")) != arguments.end()) run_vggt(arguments);
    else if (std::ranges::find(arguments, fs::path("--roma")) != arguments.end()) run_roma(arguments);
    else if (std::ranges::find(arguments, fs::path("--aliked")) != arguments.end()) run_aliked(arguments);
    else if (std::ranges::find(arguments, fs::path("--kokoro")) != arguments.end()) run_kokoro(arguments);
    else run(parse(arguments));
    return 0;
  } catch (const std::exception& error) {
    try {
      write_text(kDepthAiErrorTag, error.what());
    } catch (const std::exception&) {
      return 2;
    }
    return 1;
  }
}
