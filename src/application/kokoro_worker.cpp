#include "kokoro_worker.hpp"
#include "depth_ai_protocol.hpp"
#include "depth_ai_worker_io.hpp"
#include <onnxruntime_c_api.h>
#include <array>
#include <cstdint>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace vecto::application::worker {
namespace {
namespace fs = std::filesystem;

struct Arguments final {
  fs::path model, runtime;
};

Arguments parse(const std::vector<fs::path>& values) {
  Arguments arguments;
  for (std::size_t i = 1; i + 1 < values.size(); ++i) {
    const auto& name = values[i];
    const auto& value = values[++i];
    if (name == "--kokoro") arguments.model = value;
    else if (name == "--runtime") arguments.runtime = value;
  }
  if (arguments.model.empty() || arguments.runtime.empty()) throw std::invalid_argument("Missing speech worker arguments");
  return arguments;
}

template <typename T>
T read_value() {
  T value{};
  if (!read_bytes(&value, sizeof(value))) throw std::runtime_error("Vecto closed the connection");
  return value;
}

template <typename T>
void read_values(std::vector<T>& values, std::size_t count) {
  values.resize(count);
  if (count && !read_bytes(values.data(), count * sizeof(T))) throw std::runtime_error("Vecto closed the connection");
}

// The model's three inputs by role. Kokoro exports name them input_ids/tokens, style/ref_s and speed.
struct Inputs final {
  std::array<std::string, 3> names;  // ids, style, speed
  ONNXTensorElementDataType speed_type{ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT};
  std::string output;
};

class Model final {
 public:
  Model(const OrtApi* api, const Arguments& arguments) : api_(api) {
    check(api_, api_->CreateEnv(ORT_LOGGING_LEVEL_FATAL, "Vecto speech", &env_));
    check(api_, api_->CreateCpuMemoryInfo(OrtArenaAllocator, OrtMemTypeDefault, &memory_));
    OrtSessionOptions* raw{};
    check(api_, api_->CreateSessionOptions(&raw));
    const std::unique_ptr<OrtSessionOptions, decltype(OrtApi::ReleaseSessionOptions)> options(raw, api_->ReleaseSessionOptions);
    configure_cpu_threads(api_, options.get());
    check(api_, api_->CreateSession(env_, arguments.model.c_str(), options.get(), &session_));
    describe();
  }

  ~Model() {
    if (session_) api_->ReleaseSession(session_);
    if (memory_) api_->ReleaseMemoryInfo(memory_);
    if (env_) api_->ReleaseEnv(env_);
  }

  Model(const Model&) = delete;
  Model& operator=(const Model&) = delete;

  std::vector<float> speak(const std::vector<std::int64_t>& phonemes, const std::vector<float>& style, float speed) {
    std::vector<std::int64_t> ids;
    ids.reserve(phonemes.size() + 2);
    ids.push_back(0);
    ids.insert(ids.end(), phonemes.begin(), phonemes.end());
    ids.push_back(0);
    const std::array<std::int64_t, 2> ids_shape{1, std::int64_t(ids.size())};
    const std::array<std::int64_t, 2> style_shape{1, std::int64_t(kVoiceStyleSize)};
    const std::array<std::int64_t, 1> speed_shape{1};
    OwnedValue ids_value(api_), style_value(api_), speed_value(api_), output(api_);
    check(api_, api_->CreateTensorWithDataAsOrtValue(memory_, ids.data(), ids.size() * sizeof(std::int64_t), ids_shape.data(),
                                                     ids_shape.size(), ONNX_TENSOR_ELEMENT_DATA_TYPE_INT64, &ids_value.value));
    auto style_copy = style;
    check(api_, api_->CreateTensorWithDataAsOrtValue(memory_, style_copy.data(), style_copy.size() * sizeof(float),
                                                     style_shape.data(), style_shape.size(),
                                                     ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT, &style_value.value));
    // Some exports take speed as float32, others as int32 or float64.
    float speed_float = speed;
    double speed_double = speed;
    std::int32_t speed_int = std::int32_t(speed + .5F);
    void* speed_data = &speed_float;
    std::size_t speed_bytes = sizeof(speed_float);
    if (inputs_.speed_type == ONNX_TENSOR_ELEMENT_DATA_TYPE_DOUBLE) {
      speed_data = &speed_double;
      speed_bytes = sizeof(speed_double);
    } else if (inputs_.speed_type == ONNX_TENSOR_ELEMENT_DATA_TYPE_INT32) {
      speed_data = &speed_int;
      speed_bytes = sizeof(speed_int);
    }
    check(api_, api_->CreateTensorWithDataAsOrtValue(memory_, speed_data, speed_bytes, speed_shape.data(), speed_shape.size(),
                                                     inputs_.speed_type, &speed_value.value));
    const std::array<const char*, 3> names{inputs_.names[0].c_str(), inputs_.names[1].c_str(), inputs_.names[2].c_str()};
    const std::array<const OrtValue*, 3> values{ids_value.value, style_value.value, speed_value.value};
    const char* output_name = inputs_.output.c_str();
    check(api_, api_->Run(session_, nullptr, names.data(), values.data(), values.size(), &output_name, 1, &output.value));
    OrtTensorTypeAndShapeInfo* info{};
    check(api_, api_->GetTensorTypeAndShape(output.value, &info));
    const std::unique_ptr<OrtTensorTypeAndShapeInfo, decltype(OrtApi::ReleaseTensorTypeAndShapeInfo)> owner(
        info, api_->ReleaseTensorTypeAndShapeInfo);
    std::size_t count{};
    check(api_, api_->GetTensorShapeElementCount(info, &count));
    if (count > kVoiceMaxSamples) throw std::runtime_error("The voice model produced too much audio");
    return tensor_floats(api_, output.value, count);
  }

 private:
  std::string name_of(std::size_t index, bool input) {
    OrtAllocator* allocator{};
    check(api_, api_->GetAllocatorWithDefaultOptions(&allocator));
    char* raw{};
    if (input) check(api_, api_->SessionGetInputName(session_, index, allocator, &raw));
    else check(api_, api_->SessionGetOutputName(session_, index, allocator, &raw));
    std::string name(raw);
    check(api_, api_->AllocatorFree(allocator, raw));
    return name;
  }

  void describe() {
    std::size_t count{};
    check(api_, api_->SessionGetInputCount(session_, &count));
    for (std::size_t i = 0; i < count; ++i) {
      const auto name = name_of(i, true);
      if (name == "input_ids" || name == "tokens") {
        inputs_.names[0] = name;
      } else if (name == "style" || name == "ref_s") {
        inputs_.names[1] = name;
      } else if (name == "speed") {
        inputs_.names[2] = name;
        OrtTypeInfo* type{};
        check(api_, api_->SessionGetInputTypeInfo(session_, i, &type));
        const std::unique_ptr<OrtTypeInfo, decltype(OrtApi::ReleaseTypeInfo)> owner(type, api_->ReleaseTypeInfo);
        const OrtTensorTypeAndShapeInfo* tensor{};
        check(api_, api_->CastTypeInfoToTensorInfo(type, &tensor));
        check(api_, api_->GetTensorElementType(tensor, &inputs_.speed_type));
      }
    }
    for (const auto& name : inputs_.names) {
      if (name.empty()) throw std::runtime_error("This file is not a Kokoro voice model");
    }
    check(api_, api_->SessionGetOutputCount(session_, &count));
    if (count < 1) throw std::runtime_error("This file is not a Kokoro voice model");
    inputs_.output = name_of(0, false);
  }

  const OrtApi* api_;
  OrtEnv* env_{};
  OrtMemoryInfo* memory_{};
  OrtSession* session_{};
  Inputs inputs_;
};
}  // namespace

void run_kokoro(const std::vector<fs::path>& values) {
  const auto arguments = parse(values);
  const Library library(arguments.runtime);
  Model model(library.api(), arguments);
  write_text(kDepthAiDeviceTag, "CPU");
  std::vector<std::int64_t> phonemes;
  std::vector<float> style;
  for (;;) {
    std::uint8_t tag{};
    if (!read_bytes(&tag, 1) || tag == kDepthAiEndTag) return;
    if (tag != kVoiceSpeakTag) throw std::runtime_error("Unexpected request to the speech worker");
    const auto count = read_value<std::uint32_t>();
    if (count == 0 || count > kVoiceMaxPhonemes) throw std::runtime_error("Invalid speech request");
    read_values(phonemes, count);
    read_values(style, kVoiceStyleSize);
    const auto speed = read_value<float>();
    if (!(speed > .1F && speed < 10.F)) throw std::runtime_error("Invalid speech speed");
    const auto samples = model.speak(phonemes, style, speed);
    write_tag(kVoiceSamplesTag);
    const auto size = std::uint32_t(samples.size());
    write_bytes(&size, sizeof(size));
    if (size) write_bytes(samples.data(), samples.size() * sizeof(float));
    flush();
  }
}
}  // namespace vecto::application::worker
