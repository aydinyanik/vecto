#include "vecto/application/image_tagger.hpp"
#include <onnxruntime_c_api.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <fstream>
#include <numeric>
#include <stdexcept>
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
struct ImageTagger::Impl {
  ImageTaggerSpec spec;
#ifdef _WIN32
  HMODULE library{};
#else
  void* library{};
#endif
  const OrtApi* api{};
  OrtEnv* env{};
  OrtSessionOptions* options{};
  OrtSession* session{};
  OrtMemoryInfo* memory{};

  explicit Impl(ImageTaggerSpec value) : spec(std::move(value)) {}
  ~Impl() {
    if (api) {
      if (memory) api->ReleaseMemoryInfo(memory);
      if (session) api->ReleaseSession(session);
      if (options) api->ReleaseSessionOptions(options);
      if (env) api->ReleaseEnv(env);
    }
#ifdef _WIN32
    if (library) FreeLibrary(library);
#else
    if (library) dlclose(library);
#endif
  }
  void check(OrtStatus* status) const {
    if (!status) return;
    const std::string message = api->GetErrorMessage(status);
    api->ReleaseStatus(status);
    throw std::runtime_error("ONNX: " + message);
  }
  void initialize() {
    if (spec.side < 32 || spec.side > 1024 || spec.dimension < 1 || spec.dimension > 16384 ||
        spec.labels.empty() || spec.labels.size() > 8192 ||
        (!spec.embeddings.empty() && spec.embeddings.size() != spec.labels.size() * static_cast<std::size_t>(spec.dimension)) ||
        (spec.embeddings.empty() && static_cast<std::size_t>(spec.dimension) != spec.labels.size()))
      throw std::invalid_argument("Invalid image tagging model dimensions");
    if (spec.max_tags < 1 || spec.max_tags > 10 || std::isnan(spec.threshold) || spec.threshold == std::numeric_limits<float>::infinity() ||
        !std::isfinite(spec.logit_scale) || spec.logit_scale <= 0 || !std::isfinite(spec.logit_bias) || std::isnan(spec.max_tag_similarity) ||
        (spec.max_logit_gap && (!spec.calibrated || !std::isfinite(*spec.max_logit_gap) || *spec.max_logit_gap < 0)))
      throw std::invalid_argument("Invalid image tagging selection settings");
#ifdef _WIN32
    library = LoadLibraryExW(spec.runtime.c_str(), nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
    const auto get_api = library ? reinterpret_cast<decltype(&OrtGetApiBase)>(GetProcAddress(library, "OrtGetApiBase")) : nullptr;
#else
    library = dlopen(spec.runtime.c_str(), RTLD_NOW | RTLD_LOCAL);
    const auto get_api = library ? reinterpret_cast<decltype(&OrtGetApiBase)>(dlsym(library, "OrtGetApiBase")) : nullptr;
#endif
    if (!get_api) throw std::runtime_error("Install the optional ONNX Runtime before enabling AI tags");
    api = get_api()->GetApi(ORT_API_VERSION);
    if (!api) throw std::runtime_error("Incompatible ONNX Runtime; reinstall the optional runtime");
    check(api->CreateEnv(ORT_LOGGING_LEVEL_ERROR, "Vecto image tags", &env));
    check(api->CreateSessionOptions(&options));
    check(api->SetIntraOpNumThreads(options, 1));
    check(api->SetInterOpNumThreads(options, 1));
    check(api->SetSessionExecutionMode(options, ORT_SEQUENTIAL));
    check(api->AddSessionConfigEntry(options, "session.intra_op.allow_spinning", "0"));
    check(api->AddSessionConfigEntry(options, "session.inter_op.allow_spinning", "0"));
    check(api->AddSessionConfigEntry(options, "optimization.disable_specified_optimizers", "SimplifiedLayerNormFusion"));
    const auto size = std::filesystem::file_size(spec.model);
    if (!size || size > 512ULL * 1024 * 1024) throw std::runtime_error("Use a single-file ONNX model of at most 512 MiB");
    std::vector<char> bytes(static_cast<std::size_t>(size));
    std::ifstream input(spec.model, std::ios::binary);
    if (!input.read(bytes.data(), static_cast<std::streamsize>(size))) throw std::runtime_error("Cannot read the ONNX model");
    // Array loading requires self-contained models, without external tensor files.
    check(api->CreateSessionFromArray(env, bytes.data(), bytes.size(), options, &session));
    OrtAllocator* allocator{};
    check(api->GetAllocatorWithDefaultOptions(&allocator));
    std::size_t count{};
    check(api->SessionGetInputCount(session, &count));
    if (count != 1) throw std::runtime_error("Tagging models must expose one RGB image input");
    char* name{};
    check(api->SessionGetInputName(session, 0, allocator, &name));
    const std::string input_name(name);
    allocator->Free(allocator, name);
    if (input_name != spec.input) throw std::runtime_error("Model input does not match model.json");
    OrtTypeInfo* type{};
    check(api->SessionGetInputTypeInfo(session, 0, &type));
    const auto release = [this](OrtTypeInfo* value) { api->ReleaseTypeInfo(value); };
    std::unique_ptr<OrtTypeInfo, decltype(release)> owned(type, release);
    const OrtTensorTypeAndShapeInfo* tensor{};
    check(api->CastTypeInfoToTensorInfo(type, &tensor));
    if (!tensor) throw std::runtime_error("Model input must be an RGB tensor");
    ONNXTensorElementDataType element{};
    check(api->GetTensorElementType(tensor, &element));
    check(api->GetDimensionsCount(tensor, &count));
    if (element != ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT || count != 4)
      throw std::runtime_error("Model input must be float32 NCHW [1,3,height,width]");
    std::array<std::int64_t, 4> dimensions{};
    check(api->GetDimensions(tensor, dimensions.data(), dimensions.size()));
    const std::array<std::int64_t, 4> expected{1, 3, spec.side, spec.side};
    for (std::size_t i = 0; i < expected.size(); ++i)
      if (dimensions[i] > 0 && dimensions[i] != expected[i]) throw std::runtime_error("Model input size does not match model.json");
    check(api->CreateCpuMemoryInfo(OrtArenaAllocator, OrtMemTypeDefault, &memory));
  }
};

ImageTagger::ImageTagger(ImageTaggerSpec spec) : impl_(std::make_unique<Impl>(std::move(spec))) { impl_->initialize(); }
ImageTagger::~ImageTagger() = default;

std::vector<AssetTagScore> ImageTagger::predict(std::span<const float> pixels, std::stop_token stop) {
  auto& self = *impl_;
  const auto& spec = self.spec;
  if (stop.stop_requested()) throw std::runtime_error("AI tagging cancelled");
  if (pixels.size() != 3 * static_cast<std::size_t>(spec.side) * static_cast<std::size_t>(spec.side))
    throw std::invalid_argument("Incorrect preprocessed image size");
  const auto value_release = [&self](OrtValue* value) { if (value) self.api->ReleaseValue(value); };
  OrtValue* input{};
  const std::array<std::int64_t, 4> shape{1, 3, spec.side, spec.side};
  self.check(self.api->CreateTensorWithDataAsOrtValue(self.memory, const_cast<float*>(pixels.data()), pixels.size_bytes(),
      shape.data(), shape.size(), ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT, &input));
  std::unique_ptr<OrtValue, decltype(value_release)> owned_input(input, value_release);
  OrtRunOptions* run{};
  self.check(self.api->CreateRunOptions(&run));
  const auto run_release = [&self](OrtRunOptions* value) { self.api->ReleaseRunOptions(value); };
  std::unique_ptr<OrtRunOptions, decltype(run_release)> owned_run(run, run_release);
  std::stop_callback cancel(stop, [&self, run] {
    if (auto* status = self.api->RunOptionsSetTerminate(run)) self.api->ReleaseStatus(status);
  });
  const char* input_name = spec.input.c_str();
  const char* output_name = spec.output.c_str();
  const OrtValue* inputs[]{input};
  OrtValue* output{};
  const auto status = self.api->Run(self.session, run, &input_name, inputs, 1, &output_name, 1, &output);
  std::unique_ptr<OrtValue, decltype(value_release)> owned_output(output, value_release);
  self.check(status);
  if (stop.stop_requested()) throw std::runtime_error("AI tagging cancelled");
  OrtTensorTypeAndShapeInfo* info{};
  self.check(self.api->GetTensorTypeAndShape(output, &info));
  const auto info_release = [&self](OrtTensorTypeAndShapeInfo* value) { self.api->ReleaseTensorTypeAndShapeInfo(value); };
  std::unique_ptr<OrtTensorTypeAndShapeInfo, decltype(info_release)> owned_info(info, info_release);
  ONNXTensorElementDataType element{};
  std::size_t count{}, rank{};
  self.check(self.api->GetTensorElementType(info, &element));
  self.check(self.api->GetTensorShapeElementCount(info, &count));
  self.check(self.api->GetDimensionsCount(info, &rank));
  if (element != ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT || rank != 2 || count != static_cast<std::size_t>(spec.dimension))
    throw std::runtime_error("Model output must be float32 [1,dimension] as declared in model.json");
  std::array<std::int64_t, 2> output_shape{};
  self.check(self.api->GetDimensions(info, output_shape.data(), output_shape.size()));
  if (output_shape[0] != 1 || output_shape[1] != spec.dimension)
    throw std::runtime_error("Model output must have one row with the declared dimension");
  float* values{};
  self.check(self.api->GetTensorMutableData(output, reinterpret_cast<void**>(&values)));
  const std::span<const float> vector(values, count);
  if (std::ranges::any_of(vector, [](float value) { return !std::isfinite(value); }))
    throw std::runtime_error("Model produced invalid scores");
  double length = 1;
  if (!spec.embeddings.empty()) {
    length = std::sqrt(std::inner_product(vector.begin(), vector.end(), vector.begin(), 0.0));
    if (length < 1e-12) throw std::runtime_error("Model produced an empty image embedding");
  }
  const auto row = [&](std::size_t label) { return spec.embeddings.begin() + static_cast<std::ptrdiff_t>(label * count); };
  std::vector<float> logits(spec.labels.size()), scores(spec.labels.size());
  for (std::size_t i = 0; i < scores.size(); ++i) {
    const double raw = spec.embeddings.empty() ? values[i] : std::inner_product(vector.begin(), vector.end(), row(i), 0.0) / length;
    const double logit = spec.calibrated ? spec.logit_scale * raw + spec.logit_bias : raw;
    logits[i] = static_cast<float>(logit);
    scores[i] = static_cast<float>(spec.calibrated ? 1 / (1 + std::exp(-logit)) : raw);
  }
  std::vector<std::size_t> order(scores.size());
  std::iota(order.begin(), order.end(), std::size_t{});
  std::ranges::stable_sort(order, [&](std::size_t a, std::size_t b) { return scores[a] > scores[b]; });
  // Labels are scored independently; the best label is kept even below the threshold.
  // Later labels must clear the threshold or lie within the logit gap of the best label,
  // and must not be near-synonyms of a kept label.
  std::vector<std::size_t> kept{order.front()};
  const auto best = logits[order.front()];
  for (std::size_t i = 1; i < order.size() && kept.size() < static_cast<std::size_t>(spec.max_tags); ++i) {
    const auto label = order[i];
    if (scores[label] < spec.threshold && (!spec.max_logit_gap || best - logits[label] > *spec.max_logit_gap)) break;
    if (!spec.embeddings.empty() && std::ranges::any_of(kept, [&](std::size_t other) {
          return std::inner_product(row(label), row(label) + static_cast<std::ptrdiff_t>(count), row(other), 0.0) > spec.max_tag_similarity;
        })) continue;
    kept.push_back(label);
  }
  std::vector<AssetTagScore> result;
  result.reserve(kept.size());
  for (const auto label : kept) result.push_back({spec.labels[label], scores[label]});
  return result;
}
}  // namespace vecto::application
