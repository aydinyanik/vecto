#pragma once
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace vecto::core {
enum class RecordingInputKind : std::uint32_t { pointer, press, release, boundary };
enum class RecordingInputStatus : std::uint32_t { captured, outside, excluded, unknown };
// Raw physical desktop coordinates and the contemporaneous desktop-to-video
// mapping. Fixed-width records are retained externally, never in document JSON.
struct RecordingInput final {
  std::uint64_t microseconds{}, id{};
  std::int32_t x{}, y{}, origin_x{}, origin_y{};
  std::uint32_t width{}, height{}, mapping_revision{};
  RecordingInputKind kind{};
  std::uint32_t button{}, buttons{};
  RecordingInputStatus status{RecordingInputStatus::unknown};
  std::uint32_t native_milliseconds{};
};
struct RecordingInputFrame final {
  std::optional<RecordingInput> pointer;
  std::vector<RecordingInput> presses;
  std::string error;
};
struct RecordingInputWindow final {
  std::vector<RecordingInput> samples;
  std::string error;
};
class RecordingInputSource {
 public:
  virtual ~RecordingInputSource() = default;
  virtual RecordingInputFrame sample(double seconds, double click_duration) const = 0;
  // Includes a predecessor and successor. Implementations must bound the record
  // count and return an explicit error rather than silently truncate input.
  virtual RecordingInputWindow window(double first, double last) const = 0;
};
} // namespace vecto::core
