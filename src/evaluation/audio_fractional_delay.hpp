#pragma once
#include <array>
#include <cstddef>
#include <vector>

namespace vecto::core {
// Worker-owned circular history shared by Chorus and Vibrato. write names the
// current input slot; callers decide whether to write before or after reading.
struct AudioFractionalDelay final {
  std::vector<std::array<double, 2>> line;
  std::size_t write{};
  [[nodiscard]] double read(double delay, unsigned channel) const noexcept;
};
}
