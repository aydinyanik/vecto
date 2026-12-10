#pragma once

#include <cstdint>
#include <optional>
#include <string_view>

namespace vecto::core {

enum class MotionFamily : std::uint8_t {
  gentle, smooth, strong, sharp, extra_sharp, exponential, circular, back, elastic, bounce,
  recoil, double_hit, hold_snap, glide, punch, flutter, staircase, stutter, rubber_band,
  pendulum, heartbeat, ratchet, hesitate, rewind
};
enum class MotionDirection : std::uint8_t { in, out, in_out, out_in };
struct AnimationProcedure final {
  MotionFamily family{MotionFamily::smooth};
  MotionDirection direction{MotionDirection::in_out};
  // Positive normalized Bezier time reaches. Their sum cannot exceed one.
  double departure{1.0 / 3.0};
  double arrival{1.0 / 3.0};
  double amount{1.0};
  double oscillations{3.0};
  bool return_crossing{true};
  double peak_time{0.6};  // Fraction of A–B, for return-crossing Elastic Out.
  double tail{0.5};       // Duration after B, in multiples of A–B (15 frames for a 30-frame interval).
  friend bool operator==(const AnimationProcedure&, const AnimationProcedure&) = default;
};
[[nodiscard]] std::string_view motion_family_name(MotionFamily) noexcept;
[[nodiscard]] std::optional<MotionFamily> parse_motion_family(std::string_view) noexcept;
[[nodiscard]] std::string_view motion_direction_name(MotionDirection) noexcept;
[[nodiscard]] std::optional<MotionDirection> parse_motion_direction(std::string_view) noexcept;
[[nodiscard]] bool elastic_return_crossing(const AnimationProcedure&) noexcept;
[[nodiscard]] double sample_animation_tail(const AnimationProcedure&, double elapsed,
    double effective_duration) noexcept;
[[nodiscard]] bool valid_animation_procedure(const AnimationProcedure&) noexcept;
// Normalized progress; overshoot is intentionally not clamped.
[[nodiscard]] double sample_animation_procedure(const AnimationProcedure&, double time) noexcept;

}  // namespace vecto::core
