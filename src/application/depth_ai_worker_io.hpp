#pragma once
// What every vecto-depth-worker mode shares: the protocol stream to Vecto, the
// command line, and loading ONNX Runtime with its GPU provider plugin.
#include <onnxruntime_c_api.h>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string_view>
#include <vector>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace vecto::application::worker {
// Graphics libraries may print to stdout. The protocol keeps its own copy of the
// descriptor and stdout then points at stderr, so stray text cannot corrupt the stream.
void claim_protocol_streams();

// Throw once Vecto closed the connection.
void write_bytes(const void* data, std::size_t size);
void write_tag(std::uint8_t tag);
// Tag, little-endian uint32 byte count, UTF-8; flushes.
void write_text(std::uint8_t tag, std::string_view text);
void flush();
// False once Vecto closed the connection or cancelled.
[[nodiscard]] bool read_bytes(void* data, std::size_t size);

// Paths keep the platform's own encoding, so user folders with any characters work.
#ifdef _WIN32
[[nodiscard]] std::vector<std::filesystem::path> command_line();
#else
[[nodiscard]] std::vector<std::filesystem::path> command_line(int count, char** values);
#endif

class Library final {
 public:
  // `api_version` is the newest OrtApi this runtime build must provide.
  explicit Library(const std::filesystem::path& path, std::uint32_t api_version = ORT_API_VERSION);
  // The runtime stays loaded until the process exits: providers keep global state.
  [[nodiscard]] const OrtApi* api() const noexcept { return api_; }

 private:
#ifdef _WIN32
  HMODULE handle_{};
#else
  void* handle_{};
#endif
  const OrtApi* api_{};
};

// Throws the status message as std::runtime_error.
void check(const OrtApi* api, OrtStatus* status);

// Registers the WebGPU plugin library and appends its GPU devices. Throws without a GPU.
void append_webgpu_provider(const OrtApi* api, OrtEnv* env, OrtSessionOptions* options,
                            const std::filesystem::path& plugin);

// Half the logical cores, at most 32, without spinning idle threads.
void configure_cpu_threads(const OrtApi* api, OrtSessionOptions* options);

// The DirectML runtime is ONNX Runtime 1.24: never ask it for a newer OrtApi.
inline constexpr std::uint32_t kDirectMlApiVersion = ORT_API_VERSION < 24 ? ORT_API_VERSION : 24;

// Loads the DirectML.dll shipped beside `runtime` before the runtime itself, so Windows' own older
// copy is never used. Does nothing elsewhere or when the runtime has no DirectML.dll.
void preload_directml(const std::filesystem::path& runtime);

// Appends DirectML device 0, which cannot reuse memory patterns or run nodes in parallel.
void append_directml_provider(const OrtApi* api, OrtSessionOptions* options);

// Owns one OrtValue.
class OwnedValue final {
 public:
  explicit OwnedValue(const OrtApi* api) noexcept : api_(api) {}
  ~OwnedValue() {
    if (value) api_->ReleaseValue(value);
  }
  OwnedValue(const OwnedValue&) = delete;
  OwnedValue& operator=(const OwnedValue&) = delete;

  OrtValue* value{};

 private:
  const OrtApi* api_;
};

// A float32 or float16 tensor's values as float32. Throws unless it holds `expected` values.
[[nodiscard]] std::vector<float> tensor_floats(const OrtApi* api, const OrtValue* value, std::size_t expected);
}  // namespace vecto::application::worker
