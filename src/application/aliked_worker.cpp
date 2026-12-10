#include "aliked_worker.hpp"
#include "depth_ai_protocol.hpp"
#include "depth_ai_worker_io.hpp"
#include "vecto/core/feature_matcher.hpp"
#include <onnxruntime_c_api.h>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <stdexcept>
#include <string_view>

namespace vecto::application::worker {
namespace {
namespace fs = std::filesystem;

constexpr std::size_t kDescriptor = core::kFeatureDescriptorSize;
// ALIKED's feature maps need sides divisible by 32: the frame is padded by edge replication.
constexpr std::uint32_t kAlign = 32;
// LightGlue's own match confidence below which a match is dropped (COLMAP's default).
constexpr float kMinMatchScore = .1F;

enum class Provider { dml, webgpu, cpu };

struct Arguments final {
  fs::path extractor, matcher, runtime, plugin;
  Provider provider{Provider::cpu};
};

Arguments parse(const std::vector<fs::path>& values) {
  Arguments arguments;
  for (std::size_t i = 1; i + 1 < values.size(); ++i) {
    const auto& name = values[i];
    const auto& value = values[++i];
    if (name == "--aliked") {
      arguments.extractor = value;
    } else if (name == "--lightglue") {
      arguments.matcher = value;
    } else if (name == "--runtime") {
      arguments.runtime = value;
    } else if (name == "--plugin") {
      arguments.plugin = value;
    } else if (name == "--provider") {
      if (value == "dml") arguments.provider = Provider::dml;
      else if (value == "webgpu") arguments.provider = Provider::webgpu;
      else if (value == "cpu") arguments.provider = Provider::cpu;
      else throw std::invalid_argument("Unknown feature matcher provider");
    }
  }
  if (arguments.extractor.empty() || arguments.matcher.empty() || arguments.runtime.empty()) {
    throw std::invalid_argument("Missing feature matcher worker arguments");
  }
  if (arguments.provider == Provider::webgpu && arguments.plugin.empty()) {
    throw std::invalid_argument("The WebGPU provider needs its plugin");
  }
  return arguments;
}

std::uint32_t read_u32() {
  std::uint32_t value{};
  if (!read_bytes(&value, sizeof(value))) throw std::runtime_error("Vecto closed the connection");
  return value;
}

void read_floats(std::vector<float>& values, std::size_t count) {
  values.resize(count);
  if (count && !read_bytes(values.data(), count * sizeof(float))) throw std::runtime_error("Vecto closed the connection");
}

void write_u32(std::uint32_t value) { write_bytes(&value, sizeof(value)); }

std::size_t element_count(const OrtApi* api, const OrtValue* value) {
  OrtTensorTypeAndShapeInfo* info{};
  check(api, api->GetTensorTypeAndShape(value, &info));
  const std::unique_ptr<OrtTensorTypeAndShapeInfo, decltype(OrtApi::ReleaseTensorTypeAndShapeInfo)> owner(
      info, api->ReleaseTensorTypeAndShapeInfo);
  std::size_t count{};
  check(api, api->GetTensorShapeElementCount(info, &count));
  return count;
}

template <typename T>
const T* tensor_data(const OrtApi* api, const OrtValue* value) {
  void* data{};
  check(api, api->GetTensorMutableData(const_cast<OrtValue*>(value), &data));
  return static_cast<const T*>(data);
}

class Session final {
 public:
  Session(const OrtApi* api, OrtEnv* env) : api_(api), env_(env) {}
  ~Session() { close(); }
  Session(const Session&) = delete;
  Session& operator=(const Session&) = delete;

  void open(const fs::path& model, Provider provider, const fs::path& plugin) {
    close();
    OrtSessionOptions* raw{};
    check(api_, api_->CreateSessionOptions(&raw));
    const std::unique_ptr<OrtSessionOptions, decltype(OrtApi::ReleaseSessionOptions)> options(raw, api_->ReleaseSessionOptions);
    if (provider == Provider::dml) {
      append_directml_provider(api_, options.get());
    } else if (provider == Provider::webgpu) {
      append_webgpu_provider(api_, env_, options.get(), plugin);
    } else {
      configure_cpu_threads(api_, options.get());
    }
    check(api_, api_->CreateSession(env_, model.c_str(), options.get(), &session_));
    gpu_ = provider != Provider::cpu;
  }

  void close() noexcept {
    if (session_) api_->ReleaseSession(session_);
    session_ = nullptr;
  }

  [[nodiscard]] bool gpu() const noexcept { return gpu_; }
  [[nodiscard]] OrtSession* get() const noexcept { return session_; }

 private:
  const OrtApi* api_;
  OrtEnv* env_;
  OrtSession* session_{};
  bool gpu_{};
};

class Models final {
 public:
  Models(const OrtApi* api, const Arguments& arguments)
      : api_(api), arguments_(arguments) {
    check(api_, api_->CreateEnv(ORT_LOGGING_LEVEL_FATAL, "Vecto feature matcher", &env_));
    check(api_, api_->CreateCpuMemoryInfo(OrtArenaAllocator, OrtMemTypeDefault, &memory_));
    extractor_session_ = std::make_unique<Session>(api_, env_);
    matcher_session_ = std::make_unique<Session>(api_, env_);
    extractor_session_->open(arguments_.extractor, Provider::cpu, {});
    if (arguments_.provider != Provider::cpu) {
      try {
        matcher_session_->open(arguments_.matcher, arguments_.provider, arguments_.plugin);
      } catch (const std::exception&) {
        matcher_session_->close();
      }
    }
    if (!matcher_session_->get()) matcher_session_->open(arguments_.matcher, Provider::cpu, {});
  }

  ~Models() {
    extractor_session_.reset();
    matcher_session_.reset();
    if (memory_) api_->ReleaseMemoryInfo(memory_);
    if (env_) api_->ReleaseEnv(env_);
  }

  Models(const Models&) = delete;
  Models& operator=(const Models&) = delete;

  [[nodiscard]] std::string_view device() const noexcept { return matcher_session_->gpu() ? "GPU" : "CPU"; }

  // ALIKED on one RGB8 frame; the frame is padded to whole 32 pixel blocks.
  void extract(std::uint32_t width, std::uint32_t height, std::uint32_t max_keypoints, const std::vector<std::uint8_t>& rgb) {
    const std::uint32_t padded_width = (width + kAlign - 1) / kAlign * kAlign;
    const std::uint32_t padded_height = (height + kAlign - 1) / kAlign * kAlign;
    const std::size_t plane = std::size_t(padded_width) * padded_height;
    image_.resize(3 * plane);
    for (std::uint32_t y = 0; y < padded_height; ++y) {
      const auto* row = rgb.data() + std::size_t(std::min(y, height - 1)) * width * 3;
      for (std::uint32_t x = 0; x < padded_width; ++x) {
        const auto* pixel = row + std::size_t(std::min(x, width - 1)) * 3;
        const std::size_t at = std::size_t(y) * padded_width + x;
        for (std::size_t channel = 0; channel < 3; ++channel) image_[channel * plane + at] = float(pixel[channel]) / 255.F;
      }
    }
    const std::array<std::int64_t, 4> shape{1, 3, padded_height, padded_width};
    std::int64_t keypoints = max_keypoints;
    // No score floor: the frame always gives exactly `max_keypoints` (DirectML compiles LightGlue for
    // every new pair of set sizes, which triples its time; weak keypoints rarely survive matching).
    float min_score = 0.F;
    std::array<OwnedValue, 3> inputs{OwnedValue(api_), OwnedValue(api_), OwnedValue(api_)};
    check(api_, api_->CreateTensorWithDataAsOrtValue(memory_, image_.data(), image_.size() * sizeof(float), shape.data(),
                                                     shape.size(), ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT, &inputs[0].value));
    check(api_, api_->CreateTensorWithDataAsOrtValue(memory_, &keypoints, sizeof(keypoints), nullptr, 0,
                                                     ONNX_TENSOR_ELEMENT_DATA_TYPE_INT64, &inputs[1].value));
    check(api_, api_->CreateTensorWithDataAsOrtValue(memory_, &min_score, sizeof(min_score), nullptr, 0,
                                                     ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT, &inputs[2].value));
    constexpr std::array<const char*, 3> input_names{"image", "max_keypoints", "min_score"};
    constexpr std::array<const char*, 3> output_names{"keypoints", "descriptors", "scores"};
    const std::array<const OrtValue*, 3> raw_inputs{inputs[0].value, inputs[1].value, inputs[2].value};
    std::array<OrtValue*, 3> raw{};
    check(api_, api_->Run(extractor_session_->get(), nullptr, input_names.data(), raw_inputs.data(), raw_inputs.size(),
                          output_names.data(), output_names.size(), raw.data()));
    std::array<OwnedValue, 3> outputs{OwnedValue(api_), OwnedValue(api_), OwnedValue(api_)};
    for (std::size_t i = 0; i < raw.size(); ++i) outputs[i].value = raw[i];
    const auto count = element_count(api_, outputs[2].value);
    if (element_count(api_, outputs[0].value) != 2 * count || element_count(api_, outputs[1].value) != kDescriptor * count) {
      throw std::runtime_error("The feature extractor returned an unexpected shape");
    }
    const auto* normalised = tensor_data<float>(api_, outputs[0].value);
    const auto* descriptors = tensor_data<float>(api_, outputs[1].value);
    const auto* scores = tensor_data<float>(api_, outputs[2].value);
    // ALIKED normalises keypoints with (side - 1): -1 and 1 are the first and last pixel centres.
    std::vector<std::uint32_t> kept;
    std::vector<float> positions;
    for (std::size_t i = 0; i < count; ++i) {
      const float x = (normalised[2 * i] + 1.F) / 2.F * float(padded_width - 1) + .5F;
      const float y = (normalised[2 * i + 1] + 1.F) / 2.F * float(padded_height - 1) + .5F;
      // Kept even when found in the padding (the set size stays fixed): positions beyond the frame
      // tell the caller to ignore them.
      kept.push_back(std::uint32_t(i));
      positions.insert(positions.end(), {x, y});
    }
    write_tag(kFeatureSetTag);
    write_u32(std::uint32_t(kept.size()));
    write_bytes(positions.data(), positions.size() * sizeof(float));
    for (const auto i : kept) write_bytes(scores + i, sizeof(float));
    for (const auto i : kept) write_bytes(descriptors + std::size_t(i) * kDescriptor, kDescriptor * sizeof(float));
    flush();
  }

  struct Set final {
    std::uint32_t width{}, height{};
    std::vector<float> positions, descriptors;
  };

  void match(Set& a, Set& b) {
    if (a.positions.empty() || b.positions.empty()) {
      send_matches({});
      return;
    }
    try {
      send_matches(run_matcher(a, b));
      return;
    } catch (const std::exception&) {
      if (!matcher_session_->gpu()) throw;
    }
    // Commonly too little GPU memory: the same pair runs again on the CPU.
    matcher_session_->open(arguments_.matcher, Provider::cpu, {});
    write_text(kDepthAiDeviceTag, device());
    send_matches(run_matcher(a, b));
  }

 private:
  struct Matches final {
    std::vector<std::int64_t> partner;
    std::vector<float> score;
  };

  Matches run_matcher(Set& a, Set& b) {
    // LightGlue takes pixel positions with pixel centres at whole numbers.
    for (auto* set : {&a, &b}) {
      for (auto& value : set->positions) value -= .5F;
    }
    struct Restore final {
      Set &a, &b;
      ~Restore() {
        for (auto* set : {&a, &b}) {
          for (auto& value : set->positions) value += .5F;
        }
      }
    } restore{a, b};
    std::array<float, 2> size_a{float(a.width), float(a.height)}, size_b{float(b.width), float(b.height)};
    const auto count_a = std::int64_t(a.positions.size() / 2), count_b = std::int64_t(b.positions.size() / 2);
    const std::array<std::int64_t, 3> kpts_a{1, count_a, 2}, kpts_b{1, count_b, 2};
    const std::array<std::int64_t, 3> desc_a{1, count_a, std::int64_t(kDescriptor)}, desc_b{1, count_b, std::int64_t(kDescriptor)};
    const std::array<std::int64_t, 2> size_shape{1, 2};
    std::array<OwnedValue, 6> inputs{OwnedValue(api_), OwnedValue(api_), OwnedValue(api_),
                                     OwnedValue(api_), OwnedValue(api_), OwnedValue(api_)};
    const auto tensor = [&](std::vector<float>& values, const auto& shape, OwnedValue& out) {
      check(api_, api_->CreateTensorWithDataAsOrtValue(memory_, values.data(), values.size() * sizeof(float), shape.data(),
                                                       shape.size(), ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT, &out.value));
    };
    tensor(a.positions, kpts_a, inputs[0]);
    tensor(b.positions, kpts_b, inputs[1]);
    tensor(a.descriptors, desc_a, inputs[2]);
    tensor(b.descriptors, desc_b, inputs[3]);
    check(api_, api_->CreateTensorWithDataAsOrtValue(memory_, size_a.data(), sizeof(size_a), size_shape.data(), size_shape.size(),
                                                     ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT, &inputs[4].value));
    check(api_, api_->CreateTensorWithDataAsOrtValue(memory_, size_b.data(), sizeof(size_b), size_shape.data(), size_shape.size(),
                                                     ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT, &inputs[5].value));
    constexpr std::array<const char*, 6> input_names{"kpts0", "kpts1", "desc0", "desc1", "image_size0", "image_size1"};
    constexpr std::array<const char*, 2> output_names{"matches0", "mscores0"};
    std::array<const OrtValue*, 6> raw_inputs{};
    for (std::size_t i = 0; i < inputs.size(); ++i) raw_inputs[i] = inputs[i].value;
    std::array<OrtValue*, 2> raw{};
    check(api_, api_->Run(matcher_session_->get(), nullptr, input_names.data(), raw_inputs.data(), raw_inputs.size(),
                          output_names.data(), output_names.size(), raw.data()));
    std::array<OwnedValue, 2> outputs{OwnedValue(api_), OwnedValue(api_)};
    for (std::size_t i = 0; i < raw.size(); ++i) outputs[i].value = raw[i];
    const auto count = std::size_t(count_a);
    if (element_count(api_, outputs[0].value) != count || element_count(api_, outputs[1].value) != count) {
      throw std::runtime_error("The feature matcher returned an unexpected shape");
    }
    Matches result;
    const auto* partner = tensor_data<std::int64_t>(api_, outputs[0].value);
    const auto* score = tensor_data<float>(api_, outputs[1].value);
    result.partner.assign(partner, partner + count);
    result.score.assign(score, score + count);
    for (auto& value : result.partner) {
      if (value >= count_b) value = -1;
    }
    return result;
  }

  static void send_matches(const Matches& matches) {
    std::vector<std::uint8_t> bytes;
    std::uint32_t count{};
    for (std::size_t i = 0; i < matches.partner.size(); ++i) {
      if (matches.partner[i] < 0 || matches.score[i] < kMinMatchScore) continue;
      ++count;
      const std::array<std::uint32_t, 2> pair{std::uint32_t(i), std::uint32_t(matches.partner[i])};
      const auto* first = reinterpret_cast<const std::uint8_t*>(pair.data());
      bytes.insert(bytes.end(), first, first + sizeof(pair));
      const auto* value = reinterpret_cast<const std::uint8_t*>(&matches.score[i]);
      bytes.insert(bytes.end(), value, value + sizeof(float));
    }
    write_tag(kFeatureMatchesTag);
    write_u32(count);
    write_bytes(bytes.data(), bytes.size());
    flush();
  }

  const OrtApi* api_;
  Arguments arguments_;
  OrtEnv* env_{};
  OrtMemoryInfo* memory_{};
  std::unique_ptr<Session> extractor_session_, matcher_session_;
  std::vector<float> image_;
};

void read_set(Models::Set& set) {
  set.width = read_u32();
  set.height = read_u32();
  const auto count = read_u32();
  if (set.width == 0 || set.height == 0 || set.width > kFeatureMaxSide || set.height > kFeatureMaxSide ||
      count > kFeatureMaxKeypoints) {
    throw std::runtime_error("Invalid feature set");
  }
  read_floats(set.positions, std::size_t(count) * 2);
  read_floats(set.descriptors, std::size_t(count) * kDescriptor);
}
}  // namespace

void run_aliked(const std::vector<fs::path>& values) {
  const auto arguments = parse(values);
  std::uint32_t api_version = ORT_API_VERSION;
  if (arguments.provider == Provider::dml) {
    preload_directml(arguments.runtime);
    api_version = kDirectMlApiVersion;
  }
  const Library library(arguments.runtime, api_version);
  Models models(library.api(), arguments);
  write_text(kDepthAiDeviceTag, models.device());
  std::vector<std::uint8_t> rgb;
  Models::Set a, b;
  for (;;) {
    std::uint8_t tag{};
    if (!read_bytes(&tag, 1)) return;  // Vecto cancelled the job or closed.
    if (tag == kDepthAiEndTag) return;
    if (tag == kFeatureExtractTag) {
      const auto width = read_u32();
      const auto height = read_u32();
      const auto max_keypoints = read_u32();
      if (width == 0 || height == 0 || width > kFeatureMaxSide || height > kFeatureMaxSide || max_keypoints == 0 ||
          max_keypoints > kFeatureMaxKeypoints) {
        throw std::runtime_error("Invalid feature extraction request");
      }
      rgb.resize(std::size_t(width) * height * 3);
      if (!read_bytes(rgb.data(), rgb.size())) return;
      models.extract(width, height, max_keypoints, rgb);
    } else if (tag == kFeatureMatchTag) {
      read_set(a);
      read_set(b);
      models.match(a, b);
    } else {
      throw std::runtime_error("Invalid feature matcher request");
    }
  }
}
}  // namespace vecto::application::worker
