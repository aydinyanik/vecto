#pragma once
#include "vecto/application/recording.hpp"
#include "vecto/core/recording_input.hpp"
#include <array>
#include <chrono>
#include <fstream>
#include <stdexcept>

namespace vecto::application {
inline constexpr std::size_t input_header_size = 64, input_record_size = 64;
inline auto input_path(const std::filesystem::path& video) { auto p = video; return p.replace_extension(".input"); }
inline void put_input_word(char* out, std::uint64_t value, unsigned bytes = 4) {
  for (unsigned i = 0; i < bytes; ++i) out[i] = static_cast<char>((value >> (8*i)) & 255);
}
inline std::uint64_t input_word(const char* in, unsigned bytes = 4) {
  std::uint64_t value{};
  for (unsigned i = 0; i < bytes; ++i) value |= std::uint64_t(static_cast<unsigned char>(in[i])) << (8*i);
  return value;
}
inline void write_input(std::ostream& out, const core::RecordingInput& v) {
  std::array<char, input_record_size> bytes{};
  put_input_word(bytes.data(), v.microseconds, 8); put_input_word(bytes.data()+8, v.id, 8);
  const std::array<std::uint32_t, 12> words{std::uint32_t(v.x), std::uint32_t(v.y),
      std::uint32_t(v.origin_x), std::uint32_t(v.origin_y), v.width, v.height, v.mapping_revision,
      std::uint32_t(v.kind), v.button, v.buttons, std::uint32_t(v.status), v.native_milliseconds};
  for (unsigned i = 0; i < words.size(); ++i) put_input_word(bytes.data()+16+4*i, words[i]);
  out.write(bytes.data(), bytes.size());
  if (!out) throw std::runtime_error("Cannot save pointer/button metadata; recording is incomplete");
}
inline core::RecordingInput read_input(std::istream& in) {
  std::array<char, input_record_size> b{};
  in.read(b.data(), b.size());
  if (!in) throw std::runtime_error("Missing or truncated recording input metadata — relink the take");
  return {input_word(b.data(), 8), input_word(b.data()+8, 8),
      std::int32_t(input_word(b.data()+16)), std::int32_t(input_word(b.data()+20)),
      std::int32_t(input_word(b.data()+24)), std::int32_t(input_word(b.data()+28)),
      std::uint32_t(input_word(b.data()+32)), std::uint32_t(input_word(b.data()+36)),
      std::uint32_t(input_word(b.data()+40)), core::RecordingInputKind(input_word(b.data()+44)),
      std::uint32_t(input_word(b.data()+48)), std::uint32_t(input_word(b.data()+52)),
      core::RecordingInputStatus(input_word(b.data()+56)), std::uint32_t(input_word(b.data()+60))};
}
class NativeRecordingInput {
 public:
  virtual ~NativeRecordingInput() = default;
  virtual void check() = 0;
  virtual std::uint64_t finish() = 0;
};
std::unique_ptr<NativeRecordingInput> record_input(const CaptureTarget&, const std::filesystem::path&,
    const core::Uuid& take, std::chrono::steady_clock::time_point origin);
std::string recording_digest(const std::filesystem::path&, std::stop_token = {});
void load_recording_input(core::ImageIntent&, const std::filesystem::path&, std::stop_token);
} // namespace vecto::application
