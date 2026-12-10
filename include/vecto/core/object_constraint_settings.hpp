#pragma once
// Kind-specific settings of constraint tags (docs/features/constraints.md, catalog):
// Aim, Limit, Distance, Path Follow, Attach, Spring, Delay and Spring Chain. Every
// member is an authored, animatable value addressed as "constraint_tag.<tag>.<id>";
// the spec tables drive the property descriptors, validation and the Attributes rows.
#include <array>
#include <cmath>
#include <cstdint>
#include <optional>
#include <string_view>

namespace vecto::core {

enum class ObjectConstraintKind : std::uint8_t {
  transform, parent, ik_chain, aim, limit, distance, path_follow, attach, spring, delay, spring_chain, poses, track,
  stabilize, landmark
};
inline constexpr std::array kObjectConstraintKinds{
    ObjectConstraintKind::transform, ObjectConstraintKind::parent,      ObjectConstraintKind::ik_chain,
    ObjectConstraintKind::aim,       ObjectConstraintKind::limit,       ObjectConstraintKind::distance,
    ObjectConstraintKind::path_follow, ObjectConstraintKind::attach,    ObjectConstraintKind::spring,
    ObjectConstraintKind::delay,     ObjectConstraintKind::spring_chain, ObjectConstraintKind::poses,
    ObjectConstraintKind::track,     ObjectConstraintKind::stabilize,   ObjectConstraintKind::landmark};
// A set of constraint kinds, one bit per kind.
using ConstraintKindMask = std::uint32_t;
[[nodiscard]] constexpr ConstraintKindMask constraint_kind_bit(ObjectConstraintKind kind) noexcept {
  return ConstraintKindMask{1} << unsigned(kind);
}
static_assert(unsigned(ObjectConstraintKind::landmark) < 32, "constraint kind masks are 32 bits wide");

// The owner axis that Aim, Path Follow and Attach turn toward the target or tangent.
enum class ConstraintAxis : std::uint8_t { x_positive, x_negative, y_positive, y_negative };
// Distance: hold the distance, or keep it between a minimum and a maximum.
enum class ConstraintDistanceMode : std::uint8_t { keep, limit };
// Stabilize, per channel group: Lock removes the tracked motion entirely (the feature holds still);
// Smooth removes only the motion's deviation from its centred moving average (a steady camera).
enum class StabilizeMode : std::uint8_t { lock, smooth };
inline constexpr std::int64_t kStabilizeSmoothingMax = 300;  // frames, an initial product limit

struct ConstraintTagSettings final {
  ConstraintAxis axis{ConstraintAxis::x_positive};
  bool align{true};  // Path Follow and Attach: rotate with the curve
  bool follow_stretch{};  // Attach: scale with the bound artwork's local stretch
  // Limit, per channel the tag's channel mask enables, in its space. Rotation in
  // degrees, scale as factors.
  double position_x_min{-100}, position_x_max{100}, position_y_min{-100}, position_y_max{100};
  double rotation_min{-45}, rotation_max{45};
  double scale_x_min{0.5}, scale_x_max{2}, scale_y_min{0.5}, scale_y_max{2};
  ConstraintDistanceMode distance_mode{ConstraintDistanceMode::keep};
  double distance{100}, distance_min{0}, distance_max{100};
  // Path Follow: share of the curve's length; closed curves wrap, open ones clamp.
  double progress{};
  // Spring: natural frequency (Hz), damping ratio (1 = critical) and deviation limits
  // from the incoming pose (0 = unlimited).
  double frequency{2}, damping{0.3}, max_distance{}, max_angle{};
  double delay{0.2};  // Delay, seconds
  // Spring Chain (painting-and-animation.md section 10, Stage 9). Root and Tip values
  // blend linearly along the chain: natural frequency (Hz), damping ratio, gravity
  // (px/s², toward gravity_angle, degrees from +X with Y down) and Max Angle, each
  // joint's bend away from its animated bend (0 = unlimited). Drag (1/s) slows the
  // joints' own motion; Stretch lets lengths give (0 = rigid, 1 = free).
  double chain_frequency_root{2}, chain_frequency_tip{2}, chain_damping_root{0.4}, chain_damping_tip{0.4};
  double chain_gravity_root{}, chain_gravity_tip{}, gravity_angle{90}, drag{};
  double chain_max_angle_root{}, chain_max_angle_tip{}, chain_stretch{};
  // Simulation setup, sampled at the simulation start: seconds the start pose is held
  // before the start, and whether Spring / Spring Chain start from the state one
  // playback cycle later, so a cycle loops seamlessly.
  double pre_roll{};
  bool loop{};
  // Track (motion-tracking.md 6.2): a lost target follows its nearest valid sample of the
  // same tracked interval (deterministic source-time lookup).
  bool hold{};
  // Stabilize (motion-tracking.md 7): the source frame (presentation timestamp in the tracker's
  // stream time base, never an index into the tracked range) where the plate stays as it is; per
  // channel group Lock or Smooth; the Smooth window's radius in source frames; and Auto Scale, a
  // derived uniform zoom that just covers the plate's frame over the stabilized range.
  std::int64_t reference_frame{};
  StabilizeMode position_mode{StabilizeMode::lock}, rotation_mode{StabilizeMode::lock};
  std::int64_t smoothing{15};
  bool auto_scale{};
  // Track (TRACK-003 T3b, syntheyes-gap row 26): follow each track's landmark reprojected through the
  // solved camera instead of the tracked sample (valid where the track is lost, occluded or off the
  // frame; where the solve has no camera or landmark the tracked sample is followed).
  bool solved_point{};
  // Landmark (motion-tracking.md 6.2, TRACK-003 T3b): a rotation-only solve's landmarks are
  // directions; the owner sits this far along its direction from the camera (artboard px).
  double landmark_distance{1000};
  friend bool operator==(const ConstraintTagSettings&, const ConstraintTagSettings&) = default;
};

struct ConstraintTagNumberSpec final {
  std::string_view id, label;
  double ConstraintTagSettings::*member;
  double minimum, maximum;
  ObjectConstraintKind kind;
  double display{1};          // Attributes shows value * display
  std::string_view suffix{};  // e.g. "%", "°"
  int decimals{2};
};
inline constexpr std::array kConstraintTagNumbers{
    ConstraintTagNumberSpec{"limit.position_x_min", "Min X", &ConstraintTagSettings::position_x_min, -1e9, 1e9, ObjectConstraintKind::limit, 1, " px"},
    ConstraintTagNumberSpec{"limit.position_x_max", "Max X", &ConstraintTagSettings::position_x_max, -1e9, 1e9, ObjectConstraintKind::limit, 1, " px"},
    ConstraintTagNumberSpec{"limit.position_y_min", "Min Y", &ConstraintTagSettings::position_y_min, -1e9, 1e9, ObjectConstraintKind::limit, 1, " px"},
    ConstraintTagNumberSpec{"limit.position_y_max", "Max Y", &ConstraintTagSettings::position_y_max, -1e9, 1e9, ObjectConstraintKind::limit, 1, " px"},
    ConstraintTagNumberSpec{"limit.rotation_min", "Min Rotation", &ConstraintTagSettings::rotation_min, -1e6, 1e6, ObjectConstraintKind::limit, 1, "°"},
    ConstraintTagNumberSpec{"limit.rotation_max", "Max Rotation", &ConstraintTagSettings::rotation_max, -1e6, 1e6, ObjectConstraintKind::limit, 1, "°"},
    ConstraintTagNumberSpec{"limit.scale_x_min", "Min Scale X", &ConstraintTagSettings::scale_x_min, -1e6, 1e6, ObjectConstraintKind::limit, 100, "%", 1},
    ConstraintTagNumberSpec{"limit.scale_x_max", "Max Scale X", &ConstraintTagSettings::scale_x_max, -1e6, 1e6, ObjectConstraintKind::limit, 100, "%", 1},
    ConstraintTagNumberSpec{"limit.scale_y_min", "Min Scale Y", &ConstraintTagSettings::scale_y_min, -1e6, 1e6, ObjectConstraintKind::limit, 100, "%", 1},
    ConstraintTagNumberSpec{"limit.scale_y_max", "Max Scale Y", &ConstraintTagSettings::scale_y_max, -1e6, 1e6, ObjectConstraintKind::limit, 100, "%", 1},
    ConstraintTagNumberSpec{"distance.distance", "Distance", &ConstraintTagSettings::distance, 0, 1e9, ObjectConstraintKind::distance, 1, " px"},
    ConstraintTagNumberSpec{"distance.minimum", "Min Distance", &ConstraintTagSettings::distance_min, 0, 1e9, ObjectConstraintKind::distance, 1, " px"},
    ConstraintTagNumberSpec{"distance.maximum", "Max Distance", &ConstraintTagSettings::distance_max, 0, 1e9, ObjectConstraintKind::distance, 1, " px"},
    ConstraintTagNumberSpec{"path.progress", "Position", &ConstraintTagSettings::progress, -1000, 1000, ObjectConstraintKind::path_follow, 100, "%", 2},
    ConstraintTagNumberSpec{"spring.frequency", "Frequency", &ConstraintTagSettings::frequency, 0.05, 30, ObjectConstraintKind::spring, 1, " Hz"},
    ConstraintTagNumberSpec{"spring.damping", "Damping Ratio", &ConstraintTagSettings::damping, 0, 4, ObjectConstraintKind::spring, 100, "%", 1},
    ConstraintTagNumberSpec{"spring.max_distance", "Max Distance", &ConstraintTagSettings::max_distance, 0, 1e9, ObjectConstraintKind::spring, 1, " px"},
    ConstraintTagNumberSpec{"spring.max_angle", "Max Angle", &ConstraintTagSettings::max_angle, 0, 360, ObjectConstraintKind::spring, 1, "°"},
    ConstraintTagNumberSpec{"delay.time", "Delay", &ConstraintTagSettings::delay, 0, 10, ObjectConstraintKind::delay, 1, " s"},
    ConstraintTagNumberSpec{"chain.frequency_root", "Root Frequency", &ConstraintTagSettings::chain_frequency_root, 0.05, 30, ObjectConstraintKind::spring_chain, 1, " Hz"},
    ConstraintTagNumberSpec{"chain.frequency_tip", "Tip Frequency", &ConstraintTagSettings::chain_frequency_tip, 0.05, 30, ObjectConstraintKind::spring_chain, 1, " Hz"},
    ConstraintTagNumberSpec{"chain.damping_root", "Root Damping", &ConstraintTagSettings::chain_damping_root, 0, 4, ObjectConstraintKind::spring_chain, 100, "%", 1},
    ConstraintTagNumberSpec{"chain.damping_tip", "Tip Damping", &ConstraintTagSettings::chain_damping_tip, 0, 4, ObjectConstraintKind::spring_chain, 100, "%", 1},
    ConstraintTagNumberSpec{"chain.gravity_root", "Root Gravity", &ConstraintTagSettings::chain_gravity_root, -1e5, 1e5, ObjectConstraintKind::spring_chain, 1, " px/s²", 1},
    ConstraintTagNumberSpec{"chain.gravity_tip", "Tip Gravity", &ConstraintTagSettings::chain_gravity_tip, -1e5, 1e5, ObjectConstraintKind::spring_chain, 1, " px/s²", 1},
    ConstraintTagNumberSpec{"chain.gravity_angle", "Gravity Angle", &ConstraintTagSettings::gravity_angle, -360, 360, ObjectConstraintKind::spring_chain, 1, "°", 1},
    ConstraintTagNumberSpec{"chain.drag", "Drag", &ConstraintTagSettings::drag, 0, 100, ObjectConstraintKind::spring_chain, 1, " /s"},
    ConstraintTagNumberSpec{"chain.max_angle_root", "Root Max Angle", &ConstraintTagSettings::chain_max_angle_root, 0, 180, ObjectConstraintKind::spring_chain, 1, "°", 1},
    ConstraintTagNumberSpec{"chain.max_angle_tip", "Tip Max Angle", &ConstraintTagSettings::chain_max_angle_tip, 0, 180, ObjectConstraintKind::spring_chain, 1, "°", 1},
    ConstraintTagNumberSpec{"chain.stretch", "Stretch", &ConstraintTagSettings::chain_stretch, 0, 1, ObjectConstraintKind::spring_chain, 100, "%", 1},
    ConstraintTagNumberSpec{"chain.pre_roll", "Pre-roll", &ConstraintTagSettings::pre_roll, 0, 10, ObjectConstraintKind::spring_chain, 1, " s"},
    ConstraintTagNumberSpec{"landmark.distance", "Distance", &ConstraintTagSettings::landmark_distance, 0.001, 1e9, ObjectConstraintKind::landmark, 1, " px"},
};

struct ConstraintTagBooleanSpec final {
  std::string_view id, label;
  bool ConstraintTagSettings::*member;
  ConstraintKindMask kinds;
};
inline constexpr std::array kConstraintTagBooleans{
    ConstraintTagBooleanSpec{"align", "Align to Curve", &ConstraintTagSettings::align,
                          ConstraintKindMask(constraint_kind_bit(ObjectConstraintKind::path_follow) |
                                        constraint_kind_bit(ObjectConstraintKind::attach))},
    ConstraintTagBooleanSpec{"follow_stretch", "Follow Stretch", &ConstraintTagSettings::follow_stretch,
                          constraint_kind_bit(ObjectConstraintKind::attach)},
    ConstraintTagBooleanSpec{"loop", "Loop", &ConstraintTagSettings::loop,
                          ConstraintKindMask(constraint_kind_bit(ObjectConstraintKind::spring) |
                                        constraint_kind_bit(ObjectConstraintKind::spring_chain))},
    ConstraintTagBooleanSpec{"track.hold", "Hold", &ConstraintTagSettings::hold,
                          ConstraintKindMask(constraint_kind_bit(ObjectConstraintKind::track) |
                                        constraint_kind_bit(ObjectConstraintKind::stabilize))},
    ConstraintTagBooleanSpec{"track.auto_scale", "Auto Scale", &ConstraintTagSettings::auto_scale,
                          constraint_kind_bit(ObjectConstraintKind::stabilize)},
    ConstraintTagBooleanSpec{"track.solved_point", "Solved Point", &ConstraintTagSettings::solved_point,
                          constraint_kind_bit(ObjectConstraintKind::track)},
};

// Enumerations are stored as their names and sample with Step semantics.
struct ConstraintChoice final {
  std::string_view name, label;
};
inline constexpr std::array kConstraintAxisChoices{
    ConstraintChoice{"x_positive", "+X Axis"}, ConstraintChoice{"x_negative", "−X Axis"},
    ConstraintChoice{"y_positive", "+Y Axis"}, ConstraintChoice{"y_negative", "−Y Axis"}};
inline constexpr std::array kConstraintDistanceChoices{
    ConstraintChoice{"keep", "Keep Distance"}, ConstraintChoice{"limit", "Limit Distance"}};
inline constexpr std::array kStabilizeModeChoices{ConstraintChoice{"lock", "Lock"}, ConstraintChoice{"smooth", "Smooth"}};
inline constexpr std::string_view kConstraintAxis = "axis";
inline constexpr std::string_view kConstraintDistanceMode = "distance.mode";
// Stabilize members (integers and choices outside the spec tables).
inline constexpr std::string_view kStabilizeReferenceFrame = "track.reference_frame";
inline constexpr std::string_view kStabilizeSmoothing = "track.smoothing";
inline constexpr std::string_view kStabilizePositionMode = "track.position_mode";
inline constexpr std::string_view kStabilizeRotationMode = "track.rotation_mode";
inline constexpr ConstraintKindMask kConstraintAxisKinds = ConstraintKindMask(
    constraint_kind_bit(ObjectConstraintKind::aim) | constraint_kind_bit(ObjectConstraintKind::path_follow) |
    constraint_kind_bit(ObjectConstraintKind::attach));

[[nodiscard]] inline const ConstraintTagNumberSpec* constraint_tag_number(std::string_view id) noexcept {
  for (const auto& spec : kConstraintTagNumbers) if (spec.id == id) return &spec;
  return nullptr;
}
[[nodiscard]] inline const ConstraintTagBooleanSpec* constraint_tag_boolean(std::string_view id) noexcept {
  for (const auto& spec : kConstraintTagBooleans) if (spec.id == id) return &spec;
  return nullptr;
}
[[nodiscard]] inline bool valid_constraint_settings(const ConstraintTagSettings& value) noexcept {
  for (const auto& spec : kConstraintTagNumbers) {
    const double n = value.*spec.member;
    if (!std::isfinite(n) || n < spec.minimum || n > spec.maximum) return false;
  }
  return unsigned(value.axis) < kConstraintAxisChoices.size() &&
         unsigned(value.distance_mode) < kConstraintDistanceChoices.size() &&
         unsigned(value.position_mode) < kStabilizeModeChoices.size() &&
         unsigned(value.rotation_mode) < kStabilizeModeChoices.size() && value.smoothing >= 0 &&
         value.smoothing <= kStabilizeSmoothingMax;
}
template <std::size_t N>
[[nodiscard]] constexpr std::optional<std::size_t> constraint_choice(const std::array<ConstraintChoice, N>& choices,
                                                                     std::string_view name) noexcept {
  for (std::size_t i = 0; i < N; ++i) if (choices[i].name == name) return i;
  return std::nullopt;
}
// The owner-local direction of an axis, in degrees from +X (Y points down the artboard).
[[nodiscard]] constexpr double constraint_axis_degrees(ConstraintAxis axis) noexcept {
  switch (axis) {
    case ConstraintAxis::x_negative: return 180;
    case ConstraintAxis::y_positive: return 90;
    case ConstraintAxis::y_negative: return -90;
    default: return 0;
  }
}
}  // namespace vecto::core
