#include "vecto/application/matte_segmentation.hpp"
#include "graph_cut_segmentation.hpp"
#include <onnxruntime_c_api.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>
#include <list>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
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

namespace vecto::application {
namespace {
constexpr int kSamSide = 1024, kSamMask = 256, kInitialPoints = 6, kCorrectionPoints = 4, kCorrectionRounds = 2;
constexpr std::array<std::string_view, 3> kEmbeddings{"image_embeddings.0", "image_embeddings.1", "image_embeddings.2"};

std::uint64_t content_hash(std::span<const std::uint8_t> bytes, int width, int height) {
  std::uint64_t h = 0x9e3779b97f4a7c15ULL ^ (std::uint64_t(width) << 32 | std::uint32_t(height));
  std::size_t i = 0;
  for (; i + 8 <= bytes.size(); i += 8) {
    std::uint64_t word; std::memcpy(&word, bytes.data() + i, 8);
    h = (h ^ word) * 0xff51afd7ed558ccdULL; h ^= h >> 32;
  }
  for (; i < bytes.size(); ++i) h = (h ^ bytes[i]) * 0x100000001b3ULL;
  return h;
}

// One ONNX Runtime session pair. Encoder outputs stay on the CPU as float
// tensors and feed the decoder directly.
class SamModel final {
 public:
  SamModel(const std::filesystem::path& runtime, const std::filesystem::path& folder) {
    // A throw skips the destructor: release whatever was acquired before it.
    try {
      acquire(runtime, folder);
    } catch (...) {
      release();
      throw;
    }
  }
  ~SamModel() { release(); }
  SamModel(const SamModel&) = delete;
  SamModel& operator=(const SamModel&) = delete;

 private:
  void acquire(const std::filesystem::path& runtime, const std::filesystem::path& folder) {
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
    check(api_->CreateEnv(ORT_LOGGING_LEVEL_ERROR, "Vecto matte segmentation", &env_));
    check(api_->CreateSessionOptions(&options_));
    const int threads = std::clamp(int(std::thread::hardware_concurrency() / 2), 1, 16);
    check(api_->SetIntraOpNumThreads(options_, threads));
    check(api_->SetInterOpNumThreads(options_, 1));
    check(api_->SetSessionExecutionMode(options_, ORT_SEQUENTIAL));
    check(api_->AddSessionConfigEntry(options_, "session.intra_op.allow_spinning", "0"));
    check(api_->CreateCpuMemoryInfo(OrtArenaAllocator, OrtMemTypeDefault, &memory_));
    // Sessions read their external .onnx_data files next to each model.
    check(api_->CreateSession(env_, (folder / "vision_encoder.onnx").c_str(), options_, &encoder_));
    check(api_->CreateSession(env_, (folder / "prompt_encoder_mask_decoder.onnx").c_str(), options_, &decoder_));
  }
  void release() noexcept {
    if (api_) {
      if (decoder_) api_->ReleaseSession(decoder_);
      if (encoder_) api_->ReleaseSession(encoder_);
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

 public:
  struct Tensor { std::vector<float> data; std::vector<std::int64_t> shape; };
  using Embedding = std::array<Tensor, 3>;

  // The processor's square bilinear resize and ImageNet normalization.
  Embedding encode(const MatteSegmentationInput& input) const {
    std::vector<float> pixels(std::size_t(3) * kSamSide * kSamSide);
    constexpr std::array<float, 3> mean{0.485f, 0.456f, 0.406f}, deviation{0.229f, 0.224f, 0.225f};
    for (int y = 0; y < kSamSide; ++y) {
      const float v = std::clamp((y + 0.5f) * float(input.height) / kSamSide - 0.5f, 0.f, float(input.height - 1));
      const int y0 = int(v), y1 = std::min(y0 + 1, input.height - 1); const float fy = v - float(y0);
      for (int x = 0; x < kSamSide; ++x) {
        const float u = std::clamp((x + 0.5f) * float(input.width) / kSamSide - 0.5f, 0.f, float(input.width - 1));
        const int x0 = int(u), x1 = std::min(x0 + 1, input.width - 1); const float fx = u - float(x0);
        for (int c = 0; c < 3; ++c) {
          const auto at = [&](int px, int py) { return float(input.rgb[(std::size_t(py) * input.width + px) * 3 + c]); };
          const float value = (at(x0, y0) * (1 - fx) + at(x1, y0) * fx) * (1 - fy) + (at(x0, y1) * (1 - fx) + at(x1, y1) * fx) * fy;
          pixels[(std::size_t(c) * kSamSide + y) * kSamSide + x] = (value / 255.f - mean[std::size_t(c)]) / deviation[std::size_t(c)];
        }
      }
    }
    const std::array<std::int64_t, 4> shape{1, 3, kSamSide, kSamSide};
    Value input_value(api_);
    check(api_->CreateTensorWithDataAsOrtValue(memory_, pixels.data(), pixels.size() * sizeof(float), shape.data(), shape.size(),
        ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT, &input_value.value));
    const char* input_name = "pixel_values";
    std::array<const char*, 3> output_names{kEmbeddings[0].data(), kEmbeddings[1].data(), kEmbeddings[2].data()};
    std::array<Value, 3> outputs{Value(api_), Value(api_), Value(api_)};
    std::array<OrtValue*, 3> raw{};
    check(api_->Run(encoder_, nullptr, &input_name, &input_value.value, 1, output_names.data(), 3, raw.data()));
    Embedding result;
    for (std::size_t i = 0; i < 3; ++i) { outputs[i].value = raw[i]; result[i] = read(raw[i]); }
    return result;
  }
  // Returns kSamMask x kSamMask logits of the most confident of the three
  // proposals, or with `whole` (a single click) the whole object around it.
  // `score`, when given, receives the model's predicted IoU of the returned mask.
  std::vector<float> decode(const Embedding& embedding, std::span<const float> points, std::span<const std::int64_t> labels,
                            float* score = nullptr, bool whole = false) const {
    std::vector<Value> inputs; inputs.reserve(6);
    std::vector<const char*> names;
    const auto add = [&](const char* name, const void* data, std::size_t bytes, std::span<const std::int64_t> shape,
                         ONNXTensorElementDataType type) {
      inputs.emplace_back(api_);
      check(api_->CreateTensorWithDataAsOrtValue(memory_, const_cast<void*>(data), bytes, shape.data(), shape.size(), type,
          &inputs.back().value));
      names.push_back(name);
    };
    const auto count = std::int64_t(labels.size());
    const std::array<std::int64_t, 4> point_shape{1, 1, count, 2};
    const std::array<std::int64_t, 3> label_shape{1, 1, count}, box_shape{1, 0, 4};
    const float none{};
    add("input_points", points.data(), points.size() * sizeof(float), point_shape, ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT);
    add("input_labels", labels.data(), labels.size() * sizeof(std::int64_t), label_shape, ONNX_TENSOR_ELEMENT_DATA_TYPE_INT64);
    add("input_boxes", &none, 0, box_shape, ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT);
    for (std::size_t i = 0; i < 3; ++i)
      add(kEmbeddings[i].data(), embedding[i].data.data(), embedding[i].data.size() * sizeof(float), embedding[i].shape,
          ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT);
    std::vector<const OrtValue*> values;
    for (const auto& value : inputs) values.push_back(value.value);
    std::array<const char*, 2> output_names{"iou_scores", "pred_masks"};
    std::array<OrtValue*, 2> raw{};
    check(api_->Run(decoder_, nullptr, names.data(), values.data(), values.size(), output_names.data(), 2, raw.data()));
    Value scores_value(api_), masks_value(api_); scores_value.value = raw[0]; masks_value.value = raw[1];
    const auto scores = read(raw[0]); const auto masks = read(raw[1]);
    const std::size_t plane = std::size_t(kSamMask) * kSamMask;
    if (scores.data.size() < 3 || masks.data.size() < 3 * plane || masks.shape.size() != 5 || masks.shape[3] != kSamMask ||
        masks.shape[4] != kSamMask) throw std::runtime_error("Unexpected SAM decoder output");
    auto best = std::size_t(std::ranges::max_element(scores.data.begin(), scores.data.begin() + 3) - scores.data.begin());
    if (whole && !points.empty()) {
      // SAM rates parts (a shirt) far above the whole object (the person), so
      // confidence cannot pick the whole. Background proposals run along the
      // image borders and objects do not: take the largest proposal that holds
      // the click and touches the borders no more than the most confident one.
      const int cx = std::clamp(int(points[0] * kSamMask / kSamSide), 0, kSamMask - 1);
      const int cy = std::clamp(int(points[1] * kSamMask / kSamSide), 0, kSamMask - 1);
      struct Shape final {
        std::size_t area{}, border{};
        bool holds{};
      };
      std::array<Shape, 3> shapes{};
      for (std::size_t index = 0; index < 3; ++index) {
        const float* logits = masks.data.data() + index * plane;
        auto& shape = shapes[index];
        for (int y = 0; y < kSamMask; ++y)
          for (int x = 0; x < kSamMask; ++x) {
            if (logits[std::size_t(y) * kSamMask + std::size_t(x)] <= 0) continue;
            ++shape.area;
            shape.border += x == 0 || y == 0 || x == kSamMask - 1 || y == kSamMask - 1;
          }
        shape.holds = logits[std::size_t(cy) * kSamMask + std::size_t(cx)] > 0;
      }
      const auto border_limit = shapes[best].border + std::size_t(kSamMask / 16);
      for (std::size_t index = 0; index < 3; ++index) {
        const auto& shape = shapes[index];
        if (shape.holds && shape.border <= border_limit && shape.area > shapes[best].area &&
            shape.area < plane * 85 / 100)
          best = index;
      }
    }
    if (score) *score = scores.data[best];
    return {masks.data.begin() + std::ptrdiff_t(best * plane), masks.data.begin() + std::ptrdiff_t((best + 1) * plane)};
  }
 private:
  struct Value {
    explicit Value(const OrtApi* owner) : api(owner) {}
    Value(Value&& other) noexcept : api(other.api), value(std::exchange(other.value, nullptr)) {}
    Value(const Value&) = delete;
    ~Value() { if (value) api->ReleaseValue(value); }
    const OrtApi* api; OrtValue* value{};
  };
  void check(OrtStatus* status) const {
    if (!status) return;
    const std::string message = api_->GetErrorMessage(status);
    api_->ReleaseStatus(status);
    throw std::runtime_error("ONNX: " + message);
  }
  Tensor read(const OrtValue* value) const {
    OrtTensorTypeAndShapeInfo* info{};
    check(api_->GetTensorTypeAndShape(value, &info));
    std::size_t rank{}, count{}; ONNXTensorElementDataType type{};
    const auto release = [&] { api_->ReleaseTensorTypeAndShapeInfo(info); };
    try {
      check(api_->GetTensorElementType(info, &type)); check(api_->GetDimensionsCount(info, &rank));
      check(api_->GetTensorShapeElementCount(info, &count));
    } catch (...) { release(); throw; }
    Tensor tensor; tensor.shape.resize(rank);
    const auto status = api_->GetDimensions(info, tensor.shape.data(), rank);
    release(); check(status);
    if (type != ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT) throw std::runtime_error("SAM outputs must be float32");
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
  OrtSession* encoder_{};
  OrtSession* decoder_{};
};

struct State {
  std::mutex mutex;   // Guards the configuration, model and embedding cache.
  std::mutex run;     // One SAM inference at a time; each already uses many threads.
  std::filesystem::path runtime, folder;
  std::shared_ptr<SamModel> model;
  bool failed{};
  std::list<std::pair<std::uint64_t, std::shared_ptr<const SamModel::Embedding>>> embeddings;  // Most recent first.
  std::atomic<std::uint64_t> generation{1};
};
State& state() { static State instance; return instance; }

// Up to `count` farthest-point samples of the selected pixels, starting next to
// their centroid, appended in the decoder's 1024 x 1024 frame.
void sample_points(const MatteSegmentationInput& input, const std::vector<std::uint8_t>& selected, int count,
    std::int64_t label, std::vector<float>& points, std::vector<std::int64_t>& labels) {
  std::vector<std::array<float, 2>> pixels;
  double cx = 0, cy = 0;
  for (int y = 0; y < input.height; ++y) for (int x = 0; x < input.width; ++x)
    if (selected[std::size_t(y) * std::size_t(input.width) + std::size_t(x)]) {
      const float px = float(x) + .5f, py = float(y) + .5f;
      pixels.push_back({px, py}); cx += px; cy += py;
    }
  if (pixels.empty()) return;
  cx /= double(pixels.size()); cy /= double(pixels.size());
  std::vector<float> distance(pixels.size());
  for (std::size_t i = 0; i < pixels.size(); ++i)
    distance[i] = float((pixels[i][0] - cx) * (pixels[i][0] - cx) + (pixels[i][1] - cy) * (pixels[i][1] - cy));
  auto next = std::size_t(std::ranges::min_element(distance) - distance.begin());
  std::ranges::fill(distance, std::numeric_limits<float>::max());
  for (int n = 0; n < count; ++n) {
    const auto p = pixels[next];
    points.push_back(p[0] * kSamSide / float(input.width)); points.push_back(p[1] * kSamSide / float(input.height));
    labels.push_back(label);
    for (std::size_t i = 0; i < pixels.size(); ++i)
      distance[i] = std::min(distance[i], (pixels[i][0] - p[0]) * (pixels[i][0] - p[0]) + (pixels[i][1] - p[1]) * (pixels[i][1] - p[1]));
    next = std::size_t(std::ranges::max_element(distance) - distance.begin());
    if (distance[next] <= 0) break;
  }
}

// Low-resolution logits sampled bilinearly at an output pixel (the processor's upsample).
float logit_at(const std::vector<float>& logits, const MatteSegmentationInput& input, int x, int y) {
  const float v = std::clamp((float(y) + .5f) * kSamMask / float(input.height) - .5f, 0.f, float(kSamMask - 1));
  const float u = std::clamp((float(x) + .5f) * kSamMask / float(input.width) - .5f, 0.f, float(kSamMask - 1));
  const int y0 = int(v), y1 = std::min(y0 + 1, kSamMask - 1), x0 = int(u), x1 = std::min(x0 + 1, kSamMask - 1);
  const float fy = v - float(y0), fx = u - float(x0);
  const auto at = [&](int px, int py) { return logits[std::size_t(py) * kSamMask + std::size_t(px)]; };
  return (at(x0, y0) * (1 - fx) + at(x1, y0) * fx) * (1 - fy) + (at(x0, y1) * (1 - fx) + at(x1, y1) * fx) * fy;
}

// The image embedding, cached by pixel content: new prompts rerun only the decoder.
std::shared_ptr<const SamModel::Embedding> embedding_for(SamModel& model, const MatteSegmentationInput& input) {
  auto& s = state();
  const auto key = content_hash(input.rgb, input.width, input.height);
  std::shared_ptr<const SamModel::Embedding> embedding;
  {
    std::lock_guard lock(s.mutex);
    const auto found = std::ranges::find(s.embeddings, key, &decltype(s.embeddings)::value_type::first);
    if (found != s.embeddings.end()) { embedding = found->second; s.embeddings.splice(s.embeddings.begin(), s.embeddings, found); }
  }
  if (!embedding) {
    embedding = std::make_shared<const SamModel::Embedding>(model.encode(input));
    std::lock_guard lock(s.mutex);
    s.embeddings.emplace_front(key, embedding);
    while (s.embeddings.size() > 4) s.embeddings.pop_back();  // About 16 MiB each.
  }
  return embedding;
}

std::vector<float> sam_mask(SamModel& model, const MatteSegmentationInput& input) {
  const auto embedding = embedding_for(model, input);
  // SAM is trained on corrective clicks: a few Keep points first, then points
  // only where the strokes disagree with its mask. Remove points on backdrop
  // sharing the subject's colors would otherwise punch holes into the subject.
  const auto count = std::size_t(input.width) * std::size_t(input.height);
  std::vector<std::uint8_t> selected(count);
  for (std::size_t i = 0; i < count; ++i) selected[i] = input.keep[i] >= 128 && input.remove[i] < 128;
  std::vector<float> points; std::vector<std::int64_t> labels;
  sample_points(input, selected, kInitialPoints, 1, points, labels);
  auto logits = model.decode(*embedding, points, labels);
  for (int round = 0; round < kCorrectionRounds; ++round) {
    std::vector<std::uint8_t> missed(count), leaked(count);
    std::size_t misses = 0, leaks = 0;
    for (int y = 0; y < input.height; ++y) for (int x = 0; x < input.width; ++x) {
      const auto i = std::size_t(y) * std::size_t(input.width) + std::size_t(x);
      if (!selected[i] && input.remove[i] < 128) continue;
      const bool inside = logit_at(logits, input, x, y) > 0;
      if (selected[i] && !inside) { missed[i] = 1; ++misses; }
      if (input.remove[i] >= 128 && inside) { leaked[i] = 1; ++leaks; }
    }
    const std::size_t noise = count / 20000 + 1;  // Ignore stray stroke edges.
    if (misses <= noise && leaks <= noise) break;
    if (misses > noise) sample_points(input, missed, kCorrectionPoints, 1, points, labels);
    if (leaks > noise) sample_points(input, leaked, kCorrectionPoints, 0, points, labels);
    logits = model.decode(*embedding, points, labels);
  }
  // A one-texel blur removes the speckle of weak low-resolution logits.
  std::vector<float> smooth(logits.size());
  constexpr std::array<float, 7> kernel{.0044f, .054f, .242f, .3992f, .242f, .054f, .0044f};
  for (int pass = 0; pass < 2; ++pass) {
    const auto& from = pass ? smooth : logits; auto& to = pass ? logits : smooth;
    for (int y = 0; y < kSamMask; ++y) for (int x = 0; x < kSamMask; ++x) {
      float sum = 0;
      for (int k = -3; k <= 3; ++k) {
        const int px = pass ? x : std::clamp(x + k, 0, kSamMask - 1), py = pass ? std::clamp(y + k, 0, kSamMask - 1) : y;
        sum += kernel[std::size_t(k + 3)] * from[std::size_t(py) * kSamMask + std::size_t(px)];
      }
      to[std::size_t(y) * kSamMask + std::size_t(x)] = sum;
    }
  }
  // SAM's logits are mild, so a sigmoid would fade the subject; the zero crossing
  // becomes a crisp, antialiased outline for Refine Matte's Edge Band to soften.
  std::vector<float> mask(count);
  for (int y = 0; y < input.height; ++y) for (int x = 0; x < input.width; ++x)
    mask[std::size_t(y) * std::size_t(input.width) + std::size_t(x)] = std::clamp(0.5f + 4 * logit_at(logits, input, x, y), 0.f, 1.f);
  return mask;
}

// The graph cut runs at most 512 px on the long side; its labels are upsampled bilinearly.
std::vector<float> graph_cut_mask(const MatteSegmentationInput& input) {
  const int factor = std::max(1, (std::max(input.width, input.height) + 511) / 512);
  const int w = (input.width + factor - 1) / factor, h = (input.height + factor - 1) / factor;
  std::vector<std::uint8_t> rgb(std::size_t(w) * h * 3), keep(std::size_t(w) * h), remove(std::size_t(w) * h);
  for (int y = 0; y < h; ++y) for (int x = 0; x < w; ++x) {
    std::array<unsigned, 3> sum{}; unsigned k = 0, r = 0, n = 0;
    for (int sy = y * factor; sy < std::min(input.height, (y + 1) * factor); ++sy)
      for (int sx = x * factor; sx < std::min(input.width, (x + 1) * factor); ++sx) {
        const auto i = std::size_t(sy) * input.width + sx;
        for (std::size_t c = 0; c < 3; ++c) sum[c] += input.rgb[i * 3 + c];
        k = std::max<unsigned>(k, input.keep[i]); r = std::max<unsigned>(r, input.remove[i]); ++n;
      }
    const auto o = std::size_t(y) * w + x;
    for (std::size_t c = 0; c < 3; ++c) rgb[o * 3 + c] = std::uint8_t(sum[c] / n);
    keep[o] = std::uint8_t(k); remove[o] = std::uint8_t(r);
  }
  const auto labels = detail::graph_cut_segment(w, h, rgb, keep, remove);
  std::vector<float> mask(std::size_t(input.width) * input.height);
  for (int y = 0; y < input.height; ++y) {
    const float v = std::clamp((y + .5f) / float(factor) - .5f, 0.f, float(h - 1));
    const int y0 = int(v), y1 = std::min(y0 + 1, h - 1); const float fy = v - float(y0);
    for (int x = 0; x < input.width; ++x) {
      const float u = std::clamp((x + .5f) / float(factor) - .5f, 0.f, float(w - 1));
      const int x0 = int(u), x1 = std::min(x0 + 1, w - 1); const float fx = u - float(x0);
      const auto at = [&](int px, int py) { return float(labels[std::size_t(py) * w + px]); };
      mask[std::size_t(y) * input.width + x] =
          (at(x0, y0) * (1 - fx) + at(x1, y0) * fx) * (1 - fy) + (at(x0, y1) * (1 - fx) + at(x1, y1) * fx) * fy;
    }
  }
  return mask;
}
} // namespace

void configure_matte_segmentation_model(std::filesystem::path runtime, std::filesystem::path model) {
  auto& s = state();
  std::lock_guard lock(s.mutex);
  if (s.runtime == runtime && s.folder == model) return;
  s.runtime = std::move(runtime); s.folder = std::move(model);
  s.model.reset(); s.failed = false; s.embeddings.clear();
  ++s.generation;
}
std::uint64_t matte_segmentation_generation() { return state().generation.load(); }
bool matte_segmentation_model_configured() {
  auto& s = state();
  std::lock_guard lock(s.mutex);
  return !s.runtime.empty() && !s.folder.empty() && !s.failed;
}

namespace {
// The configured model, loaded on first use; null without one or after it failed to load.
std::shared_ptr<SamModel> configured_model() {
  auto& s = state();
  std::shared_ptr<SamModel> model;
  {
    std::unique_lock lock(s.mutex);
    if (!s.model && !s.failed && !s.runtime.empty() && !s.folder.empty()) {
      const auto runtime = s.runtime, folder = s.folder;
      lock.unlock();
      std::shared_ptr<SamModel> created; std::string error;
      try { created = std::make_shared<SamModel>(runtime, folder); } catch (const std::exception& e) { error = e.what(); }
      lock.lock();
      if (s.runtime == runtime && s.folder == folder && !s.model) {
        s.model = created; s.failed = !created;
        if (!created) std::fprintf(stderr, "Refine Matte segmentation model unavailable: %s\n", error.c_str());
      }
    }
    model = s.model;
  }
  return model;
}
} // namespace

MatteSegmentation segment_matte(const MatteSegmentationInput& input) {
  MatteSegmentation result;
  const auto count = std::size_t(std::max(input.width, 0)) * std::size_t(std::max(input.height, 0));
  if (!count || std::max(input.width, input.height) > kMatteSegmentationExtent || input.rgb.size() != count * 3 ||
      input.keep.size() != count || input.remove.size() != count) return result;
  auto& s = state();
  const auto model = configured_model();
  if (model && std::ranges::any_of(input.keep, [](auto v) { return v >= 128; })) {
    try {
      std::lock_guard run(s.run);
      result.mask = sam_mask(*model, input); result.ai = true;
    } catch (const std::exception& e) {
      std::fprintf(stderr, "Refine Matte segmentation failed: %s\n", e.what());
      result.mask.clear();
    }
  }
  if (result.mask.empty()) result.mask = graph_cut_mask(input);
  for (std::size_t i = 0; i < count; ++i)  // Remove wins over Keep, as in the trimap.
    if (input.remove[i] >= 128) result.mask[i] = 0; else if (input.keep[i] >= 128) result.mask[i] = 1;
  return result;
}

namespace {
// Graph cut fallback for prompts, at most 512 px on the long side: discs around
// the points are hard Keep/Remove seeds, and a box makes everything outside it
// background and everything inside it probable foreground (GrabCut's rectangle).
MattePromptMask graph_cut_prompt_mask(const MattePromptInput& input) {
  MattePromptMask result;
  const int factor = std::max(1, (std::max(input.width, input.height) + 511) / 512);
  const int w = (input.width + factor - 1) / factor;
  const int h = (input.height + factor - 1) / factor;
  const auto cells = std::size_t(w) * std::size_t(h);
  std::vector<std::uint8_t> rgb(cells * 3), keep(cells), remove(cells), probable;
  for (int y = 0; y < h; ++y) {
    for (int x = 0; x < w; ++x) {
      std::array<unsigned, 3> sum{};
      unsigned n = 0;
      for (int sy = y * factor; sy < std::min(input.height, (y + 1) * factor); ++sy) {
        for (int sx = x * factor; sx < std::min(input.width, (x + 1) * factor); ++sx) {
          const auto i = (std::size_t(sy) * std::size_t(input.width) + std::size_t(sx)) * 3;
          for (std::size_t c = 0; c < 3; ++c) sum[c] += input.rgb[i + c];
          ++n;
        }
      }
      const auto o = (std::size_t(y) * std::size_t(w) + std::size_t(x)) * 3;
      for (std::size_t c = 0; c < 3; ++c) rgb[o + c] = std::uint8_t(sum[c] / std::max(1U, n));
    }
  }
  // Seed discs scale with the image so a click samples enough texture for the
  // color models, yet stays inside small objects.
  const float radius = std::max(3.f, float(std::max(w, h)) * .008f);
  for (const auto& point : input.points) {
    const float cx = point.x / float(factor), cy = point.y / float(factor);
    auto& seeds = point.positive ? keep : remove;
    for (int y = std::max(0, int(cy - radius)); y <= std::min(h - 1, int(cy + radius)); ++y) {
      for (int x = std::max(0, int(cx - radius)); x <= std::min(w - 1, int(cx + radius)); ++x) {
        const float dx = float(x) + .5f - cx, dy = float(y) + .5f - cy;
        if (dx * dx + dy * dy <= radius * radius) seeds[std::size_t(y) * std::size_t(w) + std::size_t(x)] = 255;
      }
    }
  }
  if (input.box) {
    // Outside the box is background; inside, what differs clearly from those
    // colors starts as the object (a whole-box start is slow on flat images).
    const auto& box = *input.box;
    for (int y = 0; y < h; ++y) {
      for (int x = 0; x < w; ++x) {
        const float px = (float(x) + .5f) * float(factor), py = (float(y) + .5f) * float(factor);
        if (px < box[0] || px > box[2] || py < box[1] || py > box[3]) remove[std::size_t(y) * std::size_t(w) + std::size_t(x)] = 255;
      }
    }
    probable = detail::distinct_from_background(w, h, rgb, remove);
    for (std::size_t i = 0; i < cells; ++i)
      if (keep[i] && !remove[i]) probable[i] = 255;
  }
  const auto labels = detail::graph_cut_segment(w, h, rgb, keep, remove, 3, probable);
  result.width = w;
  result.height = h;
  result.score = 1;
  result.logits.resize(cells);
  for (std::size_t i = 0; i < cells; ++i) result.logits[i] = labels[i] ? 1.f : -1.f;
  return result;
}
} // namespace

MattePromptMask segment_matte_prompts(const MattePromptInput& input) {
  const auto count = std::size_t(std::max(input.width, 0)) * std::size_t(std::max(input.height, 0));
  if (!count || std::max(input.width, input.height) > kMatteSegmentationExtent || input.rgb.size() != count * 3) return {};
  const bool positive = input.box || std::ranges::any_of(input.points, [](const auto& p) { return p.positive; });
  if (!positive) return {};
  if (const auto model = configured_model(); model && !input.ai_disabled) {
    try {
      std::lock_guard run(state().run);
      const MatteSegmentationInput image{input.width, input.height, input.rgb, {}, {}};
      const auto embedding = embedding_for(*model, image);
      std::vector<float> points;
      std::vector<std::int64_t> labels;
      const float sx = float(kSamSide) / float(input.width), sy = float(kSamSide) / float(input.height);
      for (const auto& point : input.points) {
        points.push_back(point.x * sx);
        points.push_back(point.y * sy);
        labels.push_back(point.positive ? 1 : 0);
      }
      // A box is two corner points labelled 2 and 3, as SAM's prompt encoder embeds it.
      if (input.box) {
        const auto& box = *input.box;
        points.insert(points.end(), {box[0] * sx, box[1] * sy, box[2] * sx, box[3] * sy});
        labels.insert(labels.end(), {2, 3});
      }
      MattePromptMask result;
      const bool single_click = input.points.size() == 1 && !input.box;
      result.logits = model->decode(*embedding, points, labels, &result.score, input.whole && single_click);
      result.width = kSamMask;
      result.height = kSamMask;
      result.ai = true;
      return result;
    } catch (const std::exception& e) {
      std::fprintf(stderr, "Object segmentation failed: %s\n", e.what());
    }
  }
  return graph_cut_prompt_mask(input);
}
} // namespace vecto::application
