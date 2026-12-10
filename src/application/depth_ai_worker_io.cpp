#include "depth_ai_worker_io.hpp"
#include "depth_ai_protocol.hpp"
#include <algorithm>
#include <bit>
#include <cstdio>
#include <cstring>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#include <shellapi.h>
#else
#include <dlfcn.h>
#include <unistd.h>
#endif

namespace vecto::application::worker {
namespace {
namespace fs = std::filesystem;

constexpr std::string_view kGpuProvider = "WebGpuExecutionProvider";

std::FILE* protocol_out = nullptr;

// The first member of OrtDmlApi (dml_provider_factory.h), which the C API header does not declare.
struct DmlApiPrefix final {
  OrtStatus*(ORT_API_CALL* SessionOptionsAppendExecutionProvider_DML)(OrtSessionOptions* options, int device_id);
};

float half_to_float(std::uint16_t half) noexcept {
  const std::uint32_t sign = std::uint32_t(half & 0x8000U) << 16;
  std::uint32_t exponent = (half >> 10) & 0x1FU;
  std::uint32_t mantissa = half & 0x3FFU;
  if (exponent == 0x1FU) return std::bit_cast<float>(sign | 0x7F800000U | (mantissa << 13));
  if (exponent == 0) {
    if (mantissa == 0) return std::bit_cast<float>(sign);
    // Subnormal: normalise the mantissa.
    exponent = 1;
    while ((mantissa & 0x400U) == 0) {
      mantissa <<= 1;
      --exponent;
    }
    mantissa &= 0x3FFU;
  }
  return std::bit_cast<float>(sign | ((exponent + 112U) << 23) | (mantissa << 13));
}
}  // namespace

void claim_protocol_streams() {
#ifdef _WIN32
  _setmode(_fileno(stdin), _O_BINARY);
  const int copy = _dup(_fileno(stdout));
  _dup2(_fileno(stderr), _fileno(stdout));
  _setmode(copy, _O_BINARY);
  protocol_out = _fdopen(copy, "wb");
#else
  const int copy = dup(STDOUT_FILENO);
  dup2(STDERR_FILENO, STDOUT_FILENO);
  protocol_out = fdopen(copy, "wb");
#endif
  if (!protocol_out) throw std::runtime_error("Cannot open the depth connection");
}

void write_bytes(const void* data, std::size_t size) {
  if (std::fwrite(data, 1, size, protocol_out) != size) throw std::runtime_error("Vecto closed the depth connection");
}

void write_tag(std::uint8_t tag) {
  write_bytes(&tag, 1);
}

void write_text(std::uint8_t tag, std::string_view text) {
  const auto size = std::uint32_t(std::min<std::size_t>(text.size(), kDepthAiMaxTextBytes));
  write_tag(tag);
  write_bytes(&size, sizeof(size));
  write_bytes(text.data(), size);
  flush();
}

void flush() {
  std::fflush(protocol_out);
}

bool read_bytes(void* data, std::size_t size) {
  return std::fread(data, 1, size, stdin) == size;
}

#ifdef _WIN32
std::vector<fs::path> command_line() {
  int count{};
  const auto values = CommandLineToArgvW(GetCommandLineW(), &count);
  if (!values) throw std::runtime_error("Cannot read the depth worker arguments");
  std::vector<fs::path> result(values, values + count);
  LocalFree(values);
  return result;
}
#else
std::vector<fs::path> command_line(int count, char** values) {
  return std::vector<fs::path>(values, values + count);
}
#endif

Library::Library(const fs::path& path, std::uint32_t api_version) {
#ifdef _WIN32
  handle_ = LoadLibraryExW(path.c_str(), nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
  const auto get_api = handle_ ? reinterpret_cast<decltype(&OrtGetApiBase)>(GetProcAddress(handle_, "OrtGetApiBase")) : nullptr;
#else
  handle_ = dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL);
  const auto get_api = handle_ ? reinterpret_cast<decltype(&OrtGetApiBase)>(dlsym(handle_, "OrtGetApiBase")) : nullptr;
#endif
  if (!get_api) throw std::runtime_error("Cannot load the AI runtime");
  api_ = get_api()->GetApi(api_version);
  if (!api_) throw std::runtime_error("The AI runtime is incompatible");
}

void check(const OrtApi* api, OrtStatus* status) {
  if (!status) return;
  std::string message = api->GetErrorMessage(status);
  api->ReleaseStatus(status);
  throw std::runtime_error(message);
}

void append_webgpu_provider(const OrtApi* api, OrtEnv* env, OrtSessionOptions* options, const fs::path& plugin) {
  check(api, api->RegisterExecutionProviderLibrary(env, "VectoDepthGpu", plugin.c_str()));
  const OrtEpDevice* const* devices{};
  std::size_t count{};
  check(api, api->GetEpDevices(env, &devices, &count));
  std::vector<const OrtEpDevice*> gpu;
  for (std::size_t i = 0; i < count; ++i) {
    if (api->EpDevice_EpName(devices[i]) == kGpuProvider) gpu.push_back(devices[i]);
  }
  if (gpu.empty()) throw std::runtime_error("No GPU device");
  check(api, api->SessionOptionsAppendExecutionProvider_V2(options, env, gpu.data(), gpu.size(), nullptr, nullptr, 0));
}

void configure_cpu_threads(const OrtApi* api, OrtSessionOptions* options) {
  const int threads = std::clamp(int(std::thread::hardware_concurrency()) / 2, 1, 32);
  check(api, api->SetIntraOpNumThreads(options, threads));
  check(api, api->AddSessionConfigEntry(options, "session.intra_op.allow_spinning", "0"));
}

void preload_directml([[maybe_unused]] const fs::path& runtime) {
#ifdef _WIN32
  const auto library = runtime.parent_path() / L"DirectML.dll";
  std::error_code error;
  if (fs::exists(library, error)) {
    LoadLibraryExW(library.c_str(), nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
  }
#endif
}

void append_directml_provider(const OrtApi* api, OrtSessionOptions* options) {
  check(api, api->DisableMemPattern(options));
  check(api, api->SetSessionExecutionMode(options, ORT_SEQUENTIAL));
  const void* provider_api{};
  check(api, api->GetExecutionProviderApi("DML", kDirectMlApiVersion, &provider_api));
  const auto* dml = static_cast<const DmlApiPrefix*>(provider_api);
  if (!dml || !dml->SessionOptionsAppendExecutionProvider_DML) throw std::runtime_error("No DirectML provider");
  check(api, dml->SessionOptionsAppendExecutionProvider_DML(options, 0));
}

std::vector<float> tensor_floats(const OrtApi* api, const OrtValue* value, std::size_t expected) {
  OrtTensorTypeAndShapeInfo* info{};
  check(api, api->GetTensorTypeAndShape(value, &info));
  const std::unique_ptr<OrtTensorTypeAndShapeInfo, decltype(OrtApi::ReleaseTensorTypeAndShapeInfo)> owner(
      info, api->ReleaseTensorTypeAndShapeInfo);
  ONNXTensorElementDataType type{};
  std::size_t count{};
  check(api, api->GetTensorElementType(info, &type));
  check(api, api->GetTensorShapeElementCount(info, &count));
  if (count != expected) throw std::runtime_error("The model returned an unexpected shape");
  void* data{};
  check(api, api->GetTensorMutableData(const_cast<OrtValue*>(value), &data));
  std::vector<float> result(count);
  if (type == ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT) {
    std::memcpy(result.data(), data, count * sizeof(float));
  } else if (type == ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT16) {
    const auto* half = static_cast<const std::uint16_t*>(data);
    for (std::size_t i = 0; i < count; ++i) result[i] = half_to_float(half[i]);
  } else {
    throw std::runtime_error("The model returned an unexpected type");
  }
  return result;
}
}  // namespace vecto::application::worker
