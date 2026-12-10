#include "tracking_auto_masks.hpp"
#include "dense_cloud_frames.hpp"
#include "vecto/application/matte_segmentation.hpp"
#include "vecto/core/content_fingerprint.hpp"
#include "vecto/core/dense_point_cloud.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/motion_tracking.hpp"
#include "vecto/platform/environment.hpp"
#include <onnxruntime_c_api.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <list>
#include <mutex>
#include <stdexcept>
#include <string_view>
#include <thread>
#include <utility>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <dlfcn.h>
#endif

namespace vecto::core {
namespace {
constexpr int kDetectorSide = 640;  // D-FINE's input: the frame stretched to 640 x 640, rescaled to 0..1
constexpr int kSkySide = 320;       // the sky model's input: 320 x 320, ImageNet normalisation
constexpr float kDetectionScore = .4f;
constexpr std::size_t kMaxSubjects = 24;
// A box is segmented within itself grown by this share of its size (SAM may leak onto the ground).
constexpr float kBoxMargin = .15f;
// Subjects are dilated by this share of the mask's longer side (motion between detections).
constexpr double kSubjectDilation = .012;
constexpr std::size_t kCacheBytes = std::size_t(64) << 20;
// D-FINE's COCO labels (index order) that move on their own: person, bicycle, car, motorcycle,
// airplane, bus, train, truck, boat, and the animals bird ... giraffe.
constexpr std::array<int, 19> kMovingClasses{0, 1, 2, 3, 4, 5, 6, 7, 8, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23};
constexpr std::array<float, 3> kMean{.485f, .456f, .406f}, kDeviation{.229f, .224f, .225f};

bool traced() {
  static const bool on = vecto::platform::environment_set("VECTO_AUTO_MASK_TRACE");
  return on;
}

// One ONNX Runtime session with a single float image input.
class OnnxModel final {
 public:
  struct Tensor final {
    std::vector<float> data;
    std::vector<std::int64_t> shape;
  };

  OnnxModel(const std::filesystem::path& runtime, const std::filesystem::path& model) {
    // A throw skips the destructor: release whatever was acquired before it.
    try {
      acquire(runtime, model);
    } catch (...) {
      release();
      throw;
    }
  }
  ~OnnxModel() { release(); }
  OnnxModel(const OnnxModel&) = delete;
  OnnxModel& operator=(const OnnxModel&) = delete;

  // Every output of the model for one 1 x 3 x height x width input, in the model's order.
  [[nodiscard]] std::vector<std::pair<std::string, Tensor>> run(std::vector<float>& pixels, int width, int height) const {
    const std::array<std::int64_t, 4> shape{1, 3, height, width};
    OrtValue* input{};
    check(api_->CreateTensorWithDataAsOrtValue(memory_, pixels.data(), pixels.size() * sizeof(float), shape.data(), shape.size(),
        ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT, &input));
    const char* input_name = input_name_.c_str();
    std::vector<const char*> names;
    for (const auto& name : output_names_) names.push_back(name.c_str());
    std::vector<OrtValue*> outputs(names.size(), nullptr);
    const auto status = api_->Run(session_, nullptr, &input_name, &input, 1, names.data(), names.size(), outputs.data());
    api_->ReleaseValue(input);
    std::vector<std::pair<std::string, Tensor>> result;
    try {
      check(status);
      for (std::size_t i = 0; i < outputs.size(); ++i) result.emplace_back(output_names_[i], read(outputs[i]));
    } catch (...) {
      for (auto* value : outputs) if (value) api_->ReleaseValue(value);
      throw;
    }
    for (auto* value : outputs) if (value) api_->ReleaseValue(value);
    return result;
  }

 private:
  void acquire(const std::filesystem::path& runtime, const std::filesystem::path& model) {
#ifdef _WIN32
    library_ = LoadLibraryExW(runtime.c_str(), nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
    const auto get_api = library_ ? reinterpret_cast<decltype(&OrtGetApiBase)>(GetProcAddress(library_, "OrtGetApiBase")) : nullptr;
#else
    library_ = dlopen(runtime.c_str(), RTLD_NOW | RTLD_LOCAL);
    const auto get_api = library_ ? reinterpret_cast<decltype(&OrtGetApiBase)>(dlsym(library_, "OrtGetApiBase")) : nullptr;
#endif
    if (!get_api) throw std::runtime_error("ONNX Runtime is not installed");
    api_ = get_api()->GetApi(ORT_API_VERSION);
    if (!api_) throw std::runtime_error("Incompatible ONNX Runtime");
    check(api_->CreateEnv(ORT_LOGGING_LEVEL_ERROR, "Vecto auto masks", &env_));
    check(api_->CreateSessionOptions(&options_));
    const int threads = std::clamp(int(std::thread::hardware_concurrency() / 2), 1, 16);
    check(api_->SetIntraOpNumThreads(options_, threads));
    check(api_->SetInterOpNumThreads(options_, 1));
    check(api_->SetSessionExecutionMode(options_, ORT_SEQUENTIAL));
    check(api_->AddSessionConfigEntry(options_, "session.intra_op.allow_spinning", "0"));
    check(api_->CreateCpuMemoryInfo(OrtArenaAllocator, OrtMemTypeDefault, &memory_));
    check(api_->CreateSession(env_, model.c_str(), options_, &session_));
    OrtAllocator* allocator{};
    check(api_->GetAllocatorWithDefaultOptions(&allocator));
    const auto take = [&](char* name) {
      std::string text = name ? name : "";
      if (name) check(api_->AllocatorFree(allocator, name));
      return text;
    };
    std::size_t inputs{}, outputs{};
    check(api_->SessionGetInputCount(session_, &inputs));
    check(api_->SessionGetOutputCount(session_, &outputs));
    if (inputs != 1 || outputs == 0) throw std::runtime_error("Unexpected auto mask model inputs");
    char* name{};
    check(api_->SessionGetInputName(session_, 0, allocator, &name));
    input_name_ = take(name);
    for (std::size_t i = 0; i < outputs; ++i) {
      name = nullptr;
      check(api_->SessionGetOutputName(session_, i, allocator, &name));
      output_names_.push_back(take(name));
    }
  }
  void release() noexcept {
    if (api_) {
      if (session_) api_->ReleaseSession(session_);
      if (memory_) api_->ReleaseMemoryInfo(memory_);
      if (options_) api_->ReleaseSessionOptions(options_);
      if (env_) api_->ReleaseEnv(env_);
    }
#ifdef _WIN32
    if (library_) FreeLibrary(library_);
#else
    if (library_) dlclose(library_);
#endif
  }
  void check(OrtStatus* status) const {
    if (!status) return;
    const std::string message = api_->GetErrorMessage(status);
    api_->ReleaseStatus(status);
    throw std::runtime_error("ONNX: " + message);
  }
  [[nodiscard]] Tensor read(const OrtValue* value) const {
    OrtTensorTypeAndShapeInfo* info{};
    check(api_->GetTensorTypeAndShape(value, &info));
    std::size_t rank{}, count{};
    ONNXTensorElementDataType type{};
    const auto release_info = [&] { api_->ReleaseTensorTypeAndShapeInfo(info); };
    try {
      check(api_->GetTensorElementType(info, &type));
      check(api_->GetDimensionsCount(info, &rank));
      check(api_->GetTensorShapeElementCount(info, &count));
    } catch (...) {
      release_info();
      throw;
    }
    Tensor tensor;
    tensor.shape.resize(rank);
    const auto status = api_->GetDimensions(info, tensor.shape.data(), rank);
    release_info();
    check(status);
    if (type != ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT) throw std::runtime_error("Auto mask model outputs must be float32");
    float* data{};
    check(api_->GetTensorMutableData(const_cast<OrtValue*>(value), reinterpret_cast<void**>(&data)));
    tensor.data.assign(data, data + count);
    return tensor;
  }

#ifdef _WIN32
  HMODULE library_{};
#else
  void* library_{};
#endif
  const OrtApi* api_{};
  OrtEnv* env_{};
  OrtSessionOptions* options_{};
  OrtMemoryInfo* memory_{};
  OrtSession* session_{};
  std::string input_name_;
  std::vector<std::string> output_names_;
};

struct Models final {
  std::mutex mutex;  // the configuration and the loaded models
  std::mutex run;    // one inference at a time; each already uses many threads
  std::filesystem::path runtime, folder;
  std::shared_ptr<OnnxModel> detector, sky;
  std::string failed;
  std::atomic<std::uint64_t> generation{1};
};
Models& models() {
  static Models instance;
  return instance;
}

struct CacheEntry final {
  std::uint64_t key{};
  double seconds{};
  std::shared_ptr<const AutoMaskImage> mask;
};
struct Cache final {
  std::mutex mutex;
  std::list<CacheEntry> entries;  // oldest first
  std::size_t bytes{};
};
Cache& cache() {
  static Cache instance;
  return instance;
}

std::shared_ptr<OnnxModel> loaded(std::shared_ptr<OnnxModel> Models::*slot, const char* file) {
  auto& state = models();
  std::lock_guard lock(state.mutex);
  if (state.folder.empty() || state.runtime.empty()) throw std::runtime_error("Auto Masks needs its models: install them first");
  if (!state.failed.empty()) throw std::runtime_error(state.failed);
  if (!(state.*slot)) {
    try {
      state.*slot = std::make_shared<OnnxModel>(state.runtime, state.folder / file);
    } catch (const std::exception& error) {
      state.failed = std::string("Auto Masks could not load its models: ") + error.what();
      throw std::runtime_error(state.failed);
    }
  }
  return state.*slot;
}

struct Rgb final {
  int width{}, height{};
  std::vector<std::uint8_t> bytes;
  [[nodiscard]] float at(float u, float v, int channel) const {
    const float x = std::clamp(u, 0.f, float(width - 1)), y = std::clamp(v, 0.f, float(height - 1));
    const int x0 = int(x), y0 = int(y), x1 = std::min(x0 + 1, width - 1), y1 = std::min(y0 + 1, height - 1);
    const float fx = x - float(x0), fy = y - float(y0);
    const auto sample = [&](int px, int py) { return float(bytes[(std::size_t(py) * width + px) * 3 + channel]); };
    return (sample(x0, y0) * (1 - fx) + sample(x1, y0) * fx) * (1 - fy) + (sample(x0, y1) * (1 - fx) + sample(x1, y1) * fx) * fy;
  }
};

// The image stretched to side x side, planar, as (byte / 255 - mean) / deviation.
std::vector<float> model_input(const Rgb& image, int side, bool normalise) {
  std::vector<float> pixels(std::size_t(3) * side * side);
  for (int y = 0; y < side; ++y) {
    const float v = (y + .5f) * float(image.height) / float(side) - .5f;
    for (int x = 0; x < side; ++x) {
      const float u = (x + .5f) * float(image.width) / float(side) - .5f;
      for (int c = 0; c < 3; ++c) {
        float value = image.at(u, v, c) / 255.f;
        if (normalise) value = (value - kMean[std::size_t(c)]) / kDeviation[std::size_t(c)];
        pixels[(std::size_t(c) * side + std::size_t(y)) * side + std::size_t(x)] = value;
      }
    }
  }
  return pixels;
}

float sigmoid(float value) { return 1.f / (1.f + std::exp(-value)); }

struct Box final {
  float left{}, top{}, right{}, bottom{}, score{};
};

// D-FINE: per query, the best moving class's score and its box (centre and size, 0..1 of the image).
std::vector<Box> detect(const Rgb& image) {
  const auto model = loaded(&Models::detector, "detector.onnx");
  auto pixels = model_input(image, kDetectorSide, false);
  const auto outputs = model->run(pixels, kDetectorSide, kDetectorSide);
  const OnnxModel::Tensor *boxes{}, *logits{};
  for (const auto& [name, tensor] : outputs) {
    if (tensor.shape.size() != 3) continue;
    if (tensor.shape[2] == 4 && (!boxes || name == "pred_boxes")) boxes = &tensor;
    else if (tensor.shape[2] > kMovingClasses.back() && (!logits || name == "logits")) logits = &tensor;
  }
  if (!boxes || !logits || boxes->shape[1] != logits->shape[1]) throw std::runtime_error("Unexpected detector outputs");
  const auto queries = std::size_t(boxes->shape[1]), classes = std::size_t(logits->shape[2]);
  std::vector<Box> found;
  for (std::size_t q = 0; q < queries; ++q) {
    float best = -1e30f;
    for (const int c : kMovingClasses) best = std::max(best, logits->data[q * classes + std::size_t(c)]);
    const float score = sigmoid(best);
    if (score < kDetectionScore) continue;
    const float* b = boxes->data.data() + q * 4;
    const float w = float(image.width), h = float(image.height);
    Box box{(b[0] - b[2] / 2) * w, (b[1] - b[3] / 2) * h, (b[0] + b[2] / 2) * w, (b[1] + b[3] / 2) * h, score};
    box.left = std::clamp(box.left, 0.f, w);
    box.right = std::clamp(box.right, 0.f, w);
    box.top = std::clamp(box.top, 0.f, h);
    box.bottom = std::clamp(box.bottom, 0.f, h);
    if (box.right - box.left < 2 || box.bottom - box.top < 2) continue;
    found.push_back(box);
  }
  std::ranges::sort(found, std::ranges::greater{}, &Box::score);
  if (found.size() > kMaxSubjects) found.resize(kMaxSubjects);
  return found;
}

// SAM 2.1 Small segments each box; a box SAM cannot segment is masked whole.
std::size_t paint_subjects(const Rgb& image, const std::vector<Box>& boxes, AutoMaskImage& mask, std::vector<std::uint8_t>& subjects) {
  std::size_t segmented{};
  const float to_x = float(image.width) / float(mask.width), to_y = float(image.height) / float(mask.height);
  for (const auto& box : boxes) {
    application::MattePromptInput prompt;
    prompt.width = image.width;
    prompt.height = image.height;
    prompt.rgb = image.bytes;
    prompt.box = std::array<float, 4>{box.left, box.top, box.right, box.bottom};
    const auto result = application::segment_matte_prompts(prompt);
    const bool ai = result.ai && result.width > 0 && result.height > 0 &&
        result.logits.size() == std::size_t(result.width) * std::size_t(result.height);
    const float grow_x = (box.right - box.left) * kBoxMargin, grow_y = (box.bottom - box.top) * kBoxMargin;
    const float left = ai ? box.left - grow_x : box.left, right = ai ? box.right + grow_x : box.right;
    const float top = ai ? box.top - grow_y : box.top, bottom = ai ? box.bottom + grow_y : box.bottom;
    const int x0 = std::max(0, int(std::floor(left / to_x))), x1 = std::min(int(mask.width), int(std::ceil(right / to_x)));
    const int y0 = std::max(0, int(std::floor(top / to_y))), y1 = std::min(int(mask.height), int(std::ceil(bottom / to_y)));
    for (int y = y0; y < y1; ++y) {
      for (int x = x0; x < x1; ++x) {
        bool inside = true;
        if (ai) {
          // The logits grid is stretched over the whole input.
          const float u = (x + .5f) / float(mask.width) * float(result.width) - .5f;
          const float v = (y + .5f) / float(mask.height) * float(result.height) - .5f;
          const int gx = std::clamp(int(std::lround(u)), 0, result.width - 1), gy = std::clamp(int(std::lround(v)), 0, result.height - 1);
          inside = result.logits[std::size_t(gy) * std::size_t(result.width) + std::size_t(gx)] > 0;
        }
        if (inside) subjects[std::size_t(y) * mask.width + std::size_t(x)] = 255;
      }
    }
    ++segmented;
  }
  return segmented;
}

// A square max filter of `radius` px, horizontally then vertically.
void dilate(std::vector<std::uint8_t>& map, std::uint32_t width, std::uint32_t height, int radius) {
  if (radius <= 0) return;
  std::vector<std::uint8_t> pass(map.size());
  for (std::uint32_t y = 0; y < height; ++y) {
    for (std::uint32_t x = 0; x < width; ++x) {
      std::uint8_t value = 0;
      const int x0 = std::max(0, int(x) - radius), x1 = std::min(int(width) - 1, int(x) + radius);
      for (int i = x0; i <= x1 && !value; ++i) value = map[std::size_t(y) * width + std::size_t(i)];
      pass[std::size_t(y) * width + x] = value;
    }
  }
  for (std::uint32_t y = 0; y < height; ++y) {
    for (std::uint32_t x = 0; x < width; ++x) {
      std::uint8_t value = 0;
      const int y0 = std::max(0, int(y) - radius), y1 = std::min(int(height) - 1, int(y) + radius);
      for (int i = y0; i <= y1 && !value; ++i) value = pass[std::size_t(i) * width + x];
      map[std::size_t(y) * width + x] = value;
    }
  }
}

// The sky model's probability per pixel, thresholded at one half.
bool paint_sky(const Rgb& image, AutoMaskImage& mask) {
  const auto model = loaded(&Models::sky, "sky.onnx");
  auto pixels = model_input(image, kSkySide, true);
  const auto outputs = model->run(pixels, kSkySide, kSkySide);
  const auto plane = std::size_t(kSkySide) * kSkySide;
  if (outputs.empty() || outputs.front().second.data.size() < plane) throw std::runtime_error("Unexpected sky model output");
  const auto& values = outputs.front().second.data;
  // The model ends in a sigmoid; a logit output is mapped through one.
  const auto [lowest, highest] = std::minmax_element(values.begin(), values.begin() + std::ptrdiff_t(plane));
  const float low = *lowest, high = *highest;
  const bool logits = low < -.01f || high > 1.01f;
  if (traced())
    std::fprintf(stderr, "vecto auto mask: sky output %s range [%.3f, %.3f]\n", outputs.front().first.c_str(), double(low), double(high));
  bool any = false;
  for (std::uint32_t y = 0; y < mask.height; ++y) {
    const float v = (y + .5f) / float(mask.height) * kSkySide - .5f;
    const float fy = std::clamp(v, 0.f, float(kSkySide - 1));
    const int y0 = int(fy), y1 = std::min(y0 + 1, kSkySide - 1);
    for (std::uint32_t x = 0; x < mask.width; ++x) {
      const float u = (x + .5f) / float(mask.width) * kSkySide - .5f;
      const float fx = std::clamp(u, 0.f, float(kSkySide - 1));
      const int x0 = int(fx), x1 = std::min(x0 + 1, kSkySide - 1);
      const auto at = [&](int px, int py) { return values[std::size_t(py) * kSkySide + std::size_t(px)]; };
      const float tx = fx - float(x0), ty = fy - float(y0);
      float value = (at(x0, y0) * (1 - tx) + at(x1, y0) * tx) * (1 - ty) + (at(x0, y1) * (1 - tx) + at(x1, y1) * tx) * ty;
      if (logits) value = sigmoid(value);
      if (value > .5f) {
        mask.masked[std::size_t(y) * mask.width + x] = 255;
        any = true;
      }
    }
  }
  return any;
}

// VECTO_AUTO_MASK_DUMP=<folder>: each detection frame's image with its mask tinted (subjects red,
// sky blue) as a 24-bit BMP, for checking the models on real footage.
void dump(const Rgb& image, const AutoMaskImage& mask, const std::vector<std::uint8_t>& subjects, std::int64_t pts) {
  static const auto folder = vecto::platform::environment_value("VECTO_AUTO_MASK_DUMP");
  if (!folder || folder->empty()) return;
  const auto stride = (std::size_t(image.width) * 3 + 3) / 4 * 4;
  std::vector<std::uint8_t> bgr(stride * std::size_t(image.height), 0);
  for (int y = 0; y < image.height; ++y) {
    for (int x = 0; x < image.width; ++x) {
      const auto cell = std::size_t(std::min<std::uint32_t>(mask.height - 1, std::uint32_t(y) * mask.height / std::uint32_t(image.height))) * mask.width +
          std::min<std::uint32_t>(mask.width - 1, std::uint32_t(x) * mask.width / std::uint32_t(image.width));
      const auto pixel = std::size_t(y) * std::size_t(image.width) + std::size_t(x);
      std::array<float, 3> color{float(image.bytes[pixel * 3]), float(image.bytes[pixel * 3 + 1]), float(image.bytes[pixel * 3 + 2])};
      if (subjects[cell]) color = {color[0] * .4f + 153.f, color[1] * .4f, color[2] * .4f};
      else if (mask.masked[cell]) color = {color[0] * .5f, color[1] * .5f, color[2] * .5f + 127.f};
      // Bottom-up rows, blue first.
      auto* out = bgr.data() + std::size_t(image.height - 1 - y) * stride + std::size_t(x) * 3;
      for (int c = 0; c < 3; ++c) out[2 - c] = std::uint8_t(std::clamp(color[std::size_t(c)], 0.f, 255.f));
    }
  }
  std::vector<std::uint8_t> header(54, 0);
  const auto put = [&](std::size_t at, std::uint32_t value) {
    for (int i = 0; i < 4; ++i) header[at + std::size_t(i)] = std::uint8_t(value >> (8 * i));
  };
  header[0] = 'B';
  header[1] = 'M';
  put(2, std::uint32_t(header.size() + bgr.size()));
  put(10, 54);
  put(14, 40);
  put(18, std::uint32_t(image.width));
  put(22, std::uint32_t(image.height));
  header[26] = 1;
  header[28] = 24;
  put(34, std::uint32_t(bgr.size()));
  std::ofstream file(std::filesystem::path(*folder) / ("auto-mask-" + std::to_string(pts) + ".bmp"), std::ios::binary);
  file.write(reinterpret_cast<const char*>(header.data()), std::streamsize(header.size()));
  file.write(reinterpret_cast<const char*>(bgr.data()), std::streamsize(bgr.size()));
}

std::shared_ptr<const AutoMaskImage> compute(const ImagePixels& frame, TrackingAutoMasks mode) {
  // sRGB at SAM's input size; the detector and the sky model resample it.
  const auto longer = std::max(frame.width, frame.height);
  const double scale = std::min(1., double(application::kMatteSegmentationExtent) / double(longer));
  const auto sized = [&](std::uint32_t value, double factor) { return std::max<std::uint32_t>(16, std::uint32_t(std::lround(value * factor))); };
  Rgb image;
  image.width = int(sized(frame.width, scale));
  image.height = int(sized(frame.height, scale));
  image.bytes = dense_cloud_frame(frame, std::uint32_t(image.width), std::uint32_t(image.height), true).rgb;
  const double mask_scale = double(kAutoMaskSide) / double(longer);
  auto mask = std::make_shared<AutoMaskImage>();
  mask->width = sized(frame.width, mask_scale);
  mask->height = sized(frame.height, mask_scale);
  mask->masked.assign(std::size_t(mask->width) * mask->height, 0);
  std::vector<std::uint8_t> subjects(mask->masked.size(), 0);
  std::lock_guard run(models().run);
  if (tracking_auto_masks_subjects(mode)) {
    const auto boxes = detect(image);
    mask->subjects = paint_subjects(image, boxes, *mask, subjects);
    dilate(subjects, mask->width, mask->height, std::max(2, int(std::lround(kSubjectDilation * kAutoMaskSide))));
  }
  if (tracking_auto_masks_sky(mode)) mask->sky = paint_sky(image, *mask);
  for (std::size_t i = 0; i < subjects.size(); ++i) mask->masked[i] |= subjects[i];
  if (frame.source_frame) dump(image, *mask, subjects, frame.source_frame->pts);
  return mask;
}
} // namespace

std::string tracking_auto_mask_footage(const TrackingSourceIdentity& source) {
  return source.digest + "|" + source.interpretation + "|" + std::to_string(source.stream);
}

void configure_tracking_auto_mask_models(std::filesystem::path runtime, std::filesystem::path folder) {
  auto& state = models();
  std::lock_guard run(state.run);
  std::lock_guard lock(state.mutex);
  if (state.runtime == runtime && state.folder == folder) return;
  state.runtime = std::move(runtime);
  state.folder = std::move(folder);
  state.detector.reset();
  state.sky.reset();
  state.failed.clear();
  ++state.generation;
}

std::string tracking_auto_masks_unavailable(TrackingAutoMasks mode) {
  if (mode == TrackingAutoMasks::off) return {};
  auto& state = models();
  std::lock_guard lock(state.mutex);
  if (state.folder.empty() || state.runtime.empty() ||
      (tracking_auto_masks_subjects(mode) && !application::matte_segmentation_model_configured()))
    return "Auto Masks needs its models: choose an Auto Masks mode in the Camera Solve section to install them";
  return state.failed;
}

void merge_auto_mask(AnalysisMask& analysis, const AutoMaskImage& mask) {
  if (!analysis.width || !analysis.height || !mask.width || !mask.height) return;
  const auto width = analysis.width, height = analysis.height;
  if (analysis.usable.empty()) analysis.usable.assign(std::size_t(width) * height, 255);
  int left = analysis.any() ? analysis.left : int(width), top = analysis.any() ? analysis.top : int(height);
  int right = analysis.any() ? analysis.right : 0, bottom = analysis.any() ? analysis.bottom : 0;
  std::vector<std::uint32_t> columns(width);
  for (std::uint32_t x = 0; x < width; ++x) columns[x] = std::min(mask.width - 1, std::uint32_t((std::uint64_t(x) * mask.width) / width));
  for (std::uint32_t y = 0; y < height; ++y) {
    const auto* cells = mask.masked.data() + std::size_t(std::min(mask.height - 1, std::uint32_t((std::uint64_t(y) * mask.height) / height))) * mask.width;
    auto* row = analysis.usable.data() + std::size_t(y) * width;
    for (std::uint32_t x = 0; x < width; ++x) {
      if (!cells[columns[x]]) continue;
      row[x] = 0;
      left = std::min(left, int(x));
      right = std::max(right, int(x) + 1);
      top = std::min(top, int(y));
      bottom = std::max(bottom, int(y) + 1);
    }
  }
  if (right > left && bottom > top) {
    analysis.left = left;
    analysis.top = top;
    analysis.right = right;
    analysis.bottom = bottom;
    analysis.coverage = {};
    analysis.coverage.build_zero(analysis.usable.data(), int(width), int(height), width);
  } else {
    analysis.usable.clear();
  }
}

std::shared_ptr<TrackingAutoMaskProducer> TrackingAutoMaskProducer::make(TrackingAutoMasks mode, const std::string& footage) {
  if (mode == TrackingAutoMasks::off) return nullptr;
  ContentHasher hash;
  hash << std::string_view("tracking-auto-mask-cache-1") << std::string_view(footage) << mode << models().generation.load();
  return std::make_shared<TrackingAutoMaskProducer>(mode, hash.finish().low);
}

std::shared_ptr<const AutoMaskImage> TrackingAutoMaskProducer::mask(const ImagePixels& frame) {
  if (!frame.width || !frame.height) throw std::runtime_error("Auto Masks received an empty frame");
  const double seconds = frame.source_frame ? frame.source_frame->seconds() : frame.frame_begin;
  const double duration = frame.source_frame ? frame.source_frame->end_seconds() - seconds : frame.frame_end - frame.frame_begin;
  // A detection serves the frames of its interval after it.
  const double reach = (kAutoMaskInterval - .5) * std::max(duration, 1e-6);
  auto& store = cache();
  {
    std::lock_guard lock(store.mutex);
    const CacheEntry* best{};
    for (const auto& entry : store.entries) {
      if (entry.key != key_ || entry.seconds > seconds + 1e-6 || seconds - entry.seconds > reach) continue;
      if (!best || entry.seconds > best->seconds) best = &entry;
    }
    if (best) return best->mask;
  }
  if (const auto reason = tracking_auto_masks_unavailable(mode_); !reason.empty()) throw std::runtime_error(reason);
  const auto began = std::chrono::steady_clock::now();
  auto mask = compute(frame, mode_);
  const auto elapsed = std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - began).count();
  ++detections_;
  nanoseconds_ += elapsed;
  if (traced())
    std::fprintf(stderr, "vecto auto mask: %.3f s %zu subjects sky %d %.1f ms\n", seconds, mask->subjects, int(mask->sky), double(elapsed) * 1e-6);
  std::lock_guard lock(store.mutex);
  store.entries.push_back({key_, seconds, mask});
  store.bytes += mask->byte_size();
  while (store.bytes > kCacheBytes && store.entries.size() > 1) {
    store.bytes -= store.entries.front().mask->byte_size();
    store.entries.pop_front();
  }
  return mask;
}

std::vector<std::uint8_t> TrackingAutoMaskProducer::mask_at(const ImagePixels& frame, std::uint32_t width, std::uint32_t height) {
  const auto image = mask(frame);
  if (!width || !height || std::ranges::none_of(image->masked, [](std::uint8_t v) { return v != 0; })) return {};
  std::vector<std::uint8_t> result(std::size_t(width) * height);
  for (std::uint32_t y = 0; y < height; ++y) {
    const auto source_y = std::min(image->height - 1, std::uint32_t((std::uint64_t(y) * image->height) / height));
    for (std::uint32_t x = 0; x < width; ++x) {
      const auto source_x = std::min(image->width - 1, std::uint32_t((std::uint64_t(x) * image->width) / width));
      result[std::size_t(y) * width + x] = image->masked[std::size_t(source_y) * image->width + source_x];
    }
  }
  return result;
}
} // namespace vecto::core
