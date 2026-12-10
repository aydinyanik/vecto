#include "vggt_worker.hpp"
#include "depth_ai_protocol.hpp"
#include "depth_ai_worker_io.hpp"
#include "vecto/core/multi_view_depth.hpp"
#include <onnxruntime_c_api.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

namespace vecto::application::worker {
namespace {
namespace fs = std::filesystem;

constexpr std::size_t kSide = core::kMultiViewDepthSide;
constexpr std::size_t kSquare = kSide * kSide;
constexpr std::array<const char*, 3> kOutputNames{"pose_enc", "depth", "depth_conf"};

enum class Provider { dml, webgpu, cpu };

struct Arguments final {
  fs::path model, runtime, plugin;
  Provider provider{Provider::cpu};
};

Arguments parse(const std::vector<fs::path>& values) {
  Arguments arguments;
  for (std::size_t i = 1; i + 1 < values.size(); i += 2) {
    const auto& name = values[i];
    const auto& value = values[i + 1];
    if (name == "--vggt") {
      arguments.model = value;
    } else if (name == "--runtime") {
      arguments.runtime = value;
    } else if (name == "--plugin") {
      arguments.plugin = value;
    } else if (name == "--provider") {
      if (value == "dml") arguments.provider = Provider::dml;
      else if (value == "webgpu") arguments.provider = Provider::webgpu;
      else if (value == "cpu") arguments.provider = Provider::cpu;
      else throw std::invalid_argument("Unknown multi-view depth provider");
    }
  }
  if (arguments.model.empty() || arguments.runtime.empty()) {
    throw std::invalid_argument("Missing multi-view depth worker arguments");
  }
  if (arguments.provider == Provider::webgpu && arguments.plugin.empty()) {
    throw std::invalid_argument("The WebGPU provider needs its plugin");
  }
  return arguments;
}

// VGGT's quaternion (x, y, z, w; scalar last) to a row-major rotation.
std::array<double, 9> rotation_from_quaternion(double x, double y, double z, double w) noexcept {
  const double length = std::sqrt(x * x + y * y + z * z + w * w);
  if (length > 0) {
    x /= length;
    y /= length;
    z /= length;
    w /= length;
  } else {
    w = 1;
  }
  return {1 - 2 * (y * y + z * z), 2 * (x * y - z * w),     2 * (x * z + y * w),
          2 * (x * y + z * w),     1 - 2 * (x * x + z * z), 2 * (y * z - x * w),
          2 * (x * z - y * w),     2 * (y * z + x * w),     1 - 2 * (x * x + y * y)};
}

class VggtModel final {
 public:
  VggtModel(const OrtApi* api, const Arguments& arguments) : api_(api), arguments_(arguments) {
    check(api_, api_->CreateEnv(ORT_LOGGING_LEVEL_FATAL, "Vecto multi-view depth", &env_));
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

  ~VggtModel() {
    close_session();
    if (memory_) api_->ReleaseMemoryInfo(memory_);
    if (env_) api_->ReleaseEnv(env_);
  }

  VggtModel(const VggtModel&) = delete;
  VggtModel& operator=(const VggtModel&) = delete;

  [[nodiscard]] std::string_view device() const noexcept { return gpu_ ? "GPU" : "CPU"; }

  // pose_enc, depth and depth_conf of a padded [count, 3, 518, 518] batch, as float32.
  [[nodiscard]] std::array<std::vector<float>, 3> run(std::vector<float>& batch, std::size_t count) {
    try {
      return run_on_device(batch, count);
    } catch (const std::exception&) {
      if (!gpu_) throw;
    }
    // Commonly too little GPU memory for the window: the same window runs again on the CPU.
    close_session();
    open_cpu();
    write_text(kDepthAiDeviceTag, device());
    return run_on_device(batch, count);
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

  [[nodiscard]] std::array<std::vector<float>, 3> run_on_device(std::vector<float>& batch, std::size_t count) {
    const std::array<std::int64_t, 4> shape{std::int64_t(count), 3, std::int64_t(kSide), std::int64_t(kSide)};
    OwnedValue input(api_);
    check(api_, api_->CreateTensorWithDataAsOrtValue(memory_, batch.data(), batch.size() * sizeof(float), shape.data(),
                                                     shape.size(), ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT, &input.value));
    const char* input_name = "input_images";
    std::array<OrtValue*, 3> raw{};
    check(api_, api_->Run(session_, nullptr, &input_name, &input.value, 1, kOutputNames.data(), kOutputNames.size(),
                          raw.data()));
    std::array<OwnedValue, 3> outputs{OwnedValue(api_), OwnedValue(api_), OwnedValue(api_)};
    for (std::size_t i = 0; i < raw.size(); ++i) outputs[i].value = raw[i];
    return {tensor_floats(api_, outputs[0].value, count * 9), tensor_floats(api_, outputs[1].value, count * kSquare),
            tensor_floats(api_, outputs[2].value, count * kSquare)};
  }

  const OrtApi* api_;
  Arguments arguments_;
  OrtEnv* env_{};
  OrtMemoryInfo* memory_{};
  OrtSession* session_{};
  bool gpu_{};
};

struct Window final {
  std::uint32_t count{}, width{}, height{};
  std::vector<float> batch;
};

// Reads one window and pads it into the model's square the way VGGT's "pad" mode does:
// the frame centred, the rest white. False once Vecto closed the connection.
bool read_window(Window& window) {
  std::array<std::uint32_t, 3> header{};
  if (!read_bytes(header.data(), sizeof(header))) return false;
  const auto [count, width, height] = header;
  if (count == 0 || count > kVggtMaxWindow || width == 0 || height == 0 || width > kSide || height > kSide ||
      std::max(width, height) != kSide) {
    throw std::runtime_error("Invalid multi-view depth window");
  }
  window.count = count;
  window.width = width;
  window.height = height;
  window.batch.assign(std::size_t(count) * 3 * kSquare, 1.F);
  const std::size_t top = (kSide - height) / 2, left = (kSide - width) / 2;
  std::vector<std::uint8_t> rgb(std::size_t(width) * height * 3);
  for (std::size_t frame = 0; frame < count; ++frame) {
    if (!read_bytes(rgb.data(), rgb.size())) return false;
    float* planes = window.batch.data() + frame * 3 * kSquare;
    for (std::size_t y = 0; y < height; ++y) {
      for (std::size_t x = 0; x < width; ++x) {
        const auto* pixel = rgb.data() + (y * width + x) * 3;
        const std::size_t at = (y + top) * kSide + x + left;
        for (std::size_t channel = 0; channel < 3; ++channel) {
          planes[channel * kSquare + at] = float(pixel[channel]) / 255.F;
        }
      }
    }
  }
  return true;
}

void send_results(const Window& window, const std::array<std::vector<float>, 3>& outputs) {
  const auto& [poses, depth, confidence] = outputs;
  const std::size_t top = (kSide - window.height) / 2, left = (kSide - window.width) / 2;
  std::vector<float> row(window.width);
  for (std::size_t frame = 0; frame < window.count; ++frame) {
    const float* pose = poses.data() + frame * 9;
    const auto rotation = rotation_from_quaternion(pose[3], pose[4], pose[5], pose[6]);
    // fov_h and fov_w agree in pixels: the input is square.
    const double half = double(kSide) / 2;
    const double focal = (half / std::tan(double(pose[7]) / 2) + half / std::tan(double(pose[8]) / 2)) / 2;
    std::array<double, kVggtCameraValues> camera{};
    std::copy(rotation.begin(), rotation.end(), camera.begin());
    camera[9] = pose[0];
    camera[10] = pose[1];
    camera[11] = pose[2];
    camera[12] = focal;
    write_tag(kVggtResultTag);
    write_bytes(camera.data(), sizeof(camera));
    for (const auto* plane : {&depth, &confidence}) {
      const float* base = plane->data() + frame * kSquare;
      for (std::size_t y = 0; y < window.height; ++y) {
        write_bytes(base + (y + top) * kSide + left, window.width * sizeof(float));
      }
    }
  }
  write_tag(kDepthAiDoneTag);
  flush();
}
}  // namespace

void run_vggt(const std::vector<fs::path>& values) {
  const auto arguments = parse(values);
  std::uint32_t api_version = ORT_API_VERSION;
  if (arguments.provider == Provider::dml) {
    preload_directml(arguments.runtime);
    api_version = kDirectMlApiVersion;
  }
  const Library library(arguments.runtime, api_version);
  VggtModel model(library.api(), arguments);
  write_text(kDepthAiDeviceTag, model.device());
  Window window;
  for (;;) {
    std::uint8_t tag{};
    if (!read_bytes(&tag, 1)) return;  // Vecto cancelled the job or closed.
    if (tag == kDepthAiEndTag) return;
    if (tag != kVggtWindowTag) throw std::runtime_error("Invalid multi-view depth request");
    if (!read_window(window)) return;
    send_results(window, model.run(window.batch, window.count));
  }
}
}  // namespace vecto::application::worker
