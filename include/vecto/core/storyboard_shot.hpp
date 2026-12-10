#pragma once
// Storyboard shot details (docs/features/painting-and-animation.md, Stage 12b): the
// professional shot-list vocabulary a shot is described with. One table drives the
// Storyboard flyout chips, the card's abbreviations, tooltips, saving and the Python API.
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace vecto::core {

struct ShotChoice final {
  std::string_view token;         // saved and API name
  std::string_view label;         // chip text
  std::string_view abbreviation;  // card text
  std::string_view description;   // tooltip
};

struct ShotDetailGroup final {
  std::string_view token;
  std::string_view label;
  std::span<const ShotChoice> choices;
};

namespace shot_vocabulary {
inline constexpr std::array kSize{
    ShotChoice{"extreme_wide", "EWS", "EWS", "Extreme Wide Shot: the setting dominates; people are small or absent."},
    ShotChoice{"wide", "WS", "WS", "Wide Shot: the whole subject with plenty of setting around it."},
    ShotChoice{"full", "FS", "FS", "Full Shot: the subject head to toe, filling the frame's height."},
    ShotChoice{"medium_wide", "MWS", "MWS", "Medium Wide Shot (Cowboy): from about mid-thigh up."},
    ShotChoice{"medium", "MS", "MS", "Medium Shot: from the waist up."},
    ShotChoice{"medium_close_up", "MCU", "MCU", "Medium Close-Up (3T): from the chest up."},
    ShotChoice{"close_up", "CU", "CU", "Close-Up (2T): the face, from the shoulders up."},
    ShotChoice{"extreme_close_up", "ECU", "ECU", "Extreme Close-Up (1T): a detail such as the eyes or a hand."}};
inline constexpr std::array kFraming{
    ShotChoice{"single", "Single", "Single", "Single: one subject in frame."},
    ShotChoice{"over_the_shoulder", "OTS", "OTS", "Over-the-Shoulder: framed past a foreground subject's shoulder."},
    ShotChoice{"two_shot", "2S", "2S", "Two-Shot: two subjects in frame."},
    ShotChoice{"three_shot", "3S", "3S", "Three-Shot: three subjects in frame."},
    ShotChoice{"point_of_view", "POV", "POV", "Point-of-View: what a character sees."},
    ShotChoice{"insert", "Insert", "INS", "Insert: a close shot of an object or detail cut into the scene."}};
inline constexpr std::array kAngle{
    ShotChoice{"eye_level", "Eye Level", "EL", "Eye Level: the camera at the subject's eye height."},
    ShotChoice{"high", "High Angle", "HA", "High Angle: looking down on the subject."},
    ShotChoice{"low", "Low Angle", "LA", "Low Angle: looking up at the subject."},
    ShotChoice{"overhead", "Overhead", "OH", "Overhead (Bird's Eye): straight down from above."},
    ShotChoice{"worms_eye", "Worm's Eye", "WE", "Worm's Eye: from the ground, looking steeply up."},
    ShotChoice{"dutch", "Dutch", "DA", "Dutch Angle: the camera tilted so the horizon is slanted."},
    ShotChoice{"shoulder", "Shoulder", "SL", "Shoulder Level: the camera at the subject's shoulder height."},
    ShotChoice{"hip", "Hip", "HL", "Hip Level: the camera at the subject's hip height."},
    ShotChoice{"knee", "Knee", "KL", "Knee Level: the camera at the subject's knee height."},
    ShotChoice{"ground", "Ground", "GL", "Ground Level: the camera on the ground."}};
inline constexpr std::array kMovement{
    ShotChoice{"static", "Static", "Static", "Static: the camera does not move."},
    ShotChoice{"pan", "Pan", "Pan", "Pan: the camera turns left or right on a fixed point."},
    ShotChoice{"tilt", "Tilt", "Tilt", "Tilt: the camera turns up or down on a fixed point."},
    ShotChoice{"push_in", "Push In", "Push In", "Push In: the camera moves toward the subject."},
    ShotChoice{"pull_out", "Pull Out", "Pull Out", "Pull Out: the camera moves away from the subject."},
    ShotChoice{"zoom", "Zoom", "Zoom", "Zoom: the lens changes focal length; the camera stays put."},
    ShotChoice{"dolly", "Dolly", "Dolly", "Dolly: the camera travels on a dolly toward or away from the subject."},
    ShotChoice{"truck", "Truck", "Truck", "Truck: the camera travels sideways."},
    ShotChoice{"pedestal", "Pedestal", "Pedestal", "Pedestal: the camera rises or lowers without tilting."},
    ShotChoice{"tracking", "Tracking", "Tracking", "Tracking: the camera follows a moving subject."},
    ShotChoice{"crane", "Crane", "Crane", "Crane: the camera sweeps up, down or across on a crane or jib."},
    ShotChoice{"arc", "Arc", "Arc", "Arc: the camera circles part of the way around the subject."},
    ShotChoice{"whip_pan", "Whip Pan", "Whip Pan", "Whip Pan: a pan so fast the image blurs."},
    ShotChoice{"spin", "360 Spin", "360 Spin", "360 Spin: the camera circles the subject all the way around."}};
inline constexpr std::array kDirection{
    ShotChoice{"left", "Left", "Left", "The movement goes left."},
    ShotChoice{"right", "Right", "Right", "The movement goes right."},
    ShotChoice{"up", "Up", "Up", "The movement goes up."},
    ShotChoice{"down", "Down", "Down", "The movement goes down."},
    ShotChoice{"in", "In", "In", "The movement goes in, toward the subject."},
    ShotChoice{"out", "Out", "Out", "The movement goes out, away from the subject."},
    ShotChoice{"forward", "Forward", "Forward", "The movement goes forward, with the subject."},
    ShotChoice{"backward", "Backward", "Backward", "The movement goes backward, ahead of the subject."},
    ShotChoice{"circular", "Circular", "Circular", "The movement goes around the subject."}};
inline constexpr std::array kEquipment{
    ShotChoice{"sticks", "Sticks", "Sticks", "Sticks: a tripod."},
    ShotChoice{"hand_held", "Hand Held", "Hand Held", "Hand Held: the operator holds the camera."},
    ShotChoice{"gimbal", "Gimbal", "Gimbal", "Gimbal: a stabilizing hand-held mount."},
    ShotChoice{"steadicam", "Steadicam", "Steadicam", "Steadicam: a body-worn stabilizer."},
    ShotChoice{"dolly", "Dolly", "Dolly", "Dolly: a wheeled platform, often on track."},
    ShotChoice{"slider", "Slider", "Slider", "Slider: a short rail for small moves."},
    ShotChoice{"crane", "Crane/Jib", "Crane", "Crane or Jib: an arm that lifts and swings the camera."},
    ShotChoice{"drone", "Drone", "Drone", "Drone: an aerial camera."},
    ShotChoice{"car_mount", "Car Mount", "Car Mount", "Car Mount: the camera fixed to a vehicle."}};
inline constexpr std::array kLens{
    ShotChoice{"mm14", "14mm", "14mm", "14 mm: ultra-wide lens."},
    ShotChoice{"mm18", "18mm", "18mm", "18 mm: very wide lens."},
    ShotChoice{"mm24", "24mm", "24mm", "24 mm: wide lens."},
    ShotChoice{"mm35", "35mm", "35mm", "35 mm: moderately wide lens."},
    ShotChoice{"mm50", "50mm", "50mm", "50 mm: normal lens, close to human vision."},
    ShotChoice{"mm85", "85mm", "85mm", "85 mm: short telephoto, a portrait lens."},
    ShotChoice{"mm100", "100mm", "100mm", "100 mm: telephoto lens."},
    ShotChoice{"mm135", "135mm", "135mm", "135 mm: long telephoto lens."},
    ShotChoice{"macro", "Macro", "Macro", "Macro: a lens for very close detail."},
    ShotChoice{"fisheye", "Fisheye", "Fisheye", "Fisheye: an extreme wide lens with strong curvature."},
    ShotChoice{"anamorphic", "Anamorphic", "Anamorphic", "Anamorphic: a widescreen lens with oval bokeh and streaked flares."}};
inline constexpr std::array kFocus{
    ShotChoice{"deep", "Deep Focus", "Deep Focus", "Deep Focus: foreground and background both sharp."},
    ShotChoice{"shallow", "Shallow", "Shallow", "Shallow Focus: only the subject is sharp."},
    ShotChoice{"rack", "Rack Focus", "Rack Focus", "Rack Focus: the focus shifts from one subject to another."},
    ShotChoice{"split_diopter", "Split Diopter", "Split Diopter", "Split Diopter: near and far subjects sharp in two halves of the frame."}};
inline constexpr std::array kSpeed{
    ShotChoice{"slow_motion", "Slow Motion", "Slow Motion", "Slow Motion: shot at a high frame rate, played back slower."},
    ShotChoice{"time_lapse", "Time-Lapse", "Time-Lapse", "Time-Lapse: frames far apart, played back faster."},
    ShotChoice{"speed_ramp", "Speed Ramp", "Speed Ramp", "Speed Ramp: the speed changes during the shot."},
    ShotChoice{"reverse", "Reverse", "Reverse", "Reverse: played backward."}};
inline constexpr std::array kTransition{
    ShotChoice{"cut", "Cut", "Cut", "Cut: the next shot follows directly."},
    ShotChoice{"dissolve", "Dissolve", "Dissolve", "Dissolve: this shot blends into the next."},
    ShotChoice{"fade_out", "Fade Out", "Fade Out", "Fade Out: this shot fades to black."},
    ShotChoice{"fade_in", "Fade In", "Fade In", "Fade In: this shot fades in from black."},
    ShotChoice{"wipe", "Wipe", "Wipe", "Wipe: the next shot wipes across this one."},
    ShotChoice{"match_cut", "Match Cut", "Match Cut", "Match Cut: a cut that matches shape, motion or action."},
    ShotChoice{"smash_cut", "Smash Cut", "Smash Cut", "Smash Cut: an abrupt, jarring cut."},
    ShotChoice{"j_cut", "J-Cut", "J-Cut", "J-Cut: the next shot's sound starts before its picture."},
    ShotChoice{"l_cut", "L-Cut", "L-Cut", "L-Cut: this shot's sound continues over the next picture."}};
}  // namespace shot_vocabulary

// Detail groups, in flyout and card order. A shot stores one choice per group.
enum class ShotDetail : std::uint8_t {
  size, framing, angle, movement, direction, equipment, lens, focus, speed, transition
};
inline constexpr std::size_t kShotDetailCount = 10;

inline constexpr std::array<ShotDetailGroup, kShotDetailCount> kShotDetailGroups{
    ShotDetailGroup{"size", "Shot Size", shot_vocabulary::kSize},
    ShotDetailGroup{"framing", "Framing", shot_vocabulary::kFraming},
    ShotDetailGroup{"angle", "Angle", shot_vocabulary::kAngle},
    ShotDetailGroup{"movement", "Movement", shot_vocabulary::kMovement},
    ShotDetailGroup{"direction", "Direction", shot_vocabulary::kDirection},
    ShotDetailGroup{"equipment", "Equipment", shot_vocabulary::kEquipment},
    ShotDetailGroup{"lens", "Lens", shot_vocabulary::kLens},
    ShotDetailGroup{"focus", "Focus", shot_vocabulary::kFocus},
    ShotDetailGroup{"speed", "Speed", shot_vocabulary::kSpeed},
    ShotDetailGroup{"transition", "Transition", shot_vocabulary::kTransition}};

// One entry per group: 0 is not set, otherwise the choice's index + 1.
using ShotDetails = std::array<std::uint8_t, kShotDetailCount>;

inline constexpr std::size_t kMaximumShotText = 4096;  // Action and Dialogue, bytes each

[[nodiscard]] inline const ShotChoice* shot_choice(const ShotDetails& details, ShotDetail group) noexcept {
  const auto& choices = kShotDetailGroups[std::size_t(group)].choices;
  const auto value = details[std::size_t(group)];
  return value == 0 || value > choices.size() ? nullptr : &choices[value - 1];
}

[[nodiscard]] inline bool valid_shot_details(const ShotDetails& details) noexcept {
  for (std::size_t group = 0; group < kShotDetailCount; ++group)
    if (details[group] > kShotDetailGroups[group].choices.size()) return false;
  return true;
}

// The value of choice `token` in `group`, or nothing for an unknown token.
[[nodiscard]] inline std::optional<std::uint8_t> shot_choice_value(ShotDetail group, std::string_view token) noexcept {
  const auto& choices = kShotDetailGroups[std::size_t(group)].choices;
  for (std::size_t i = 0; i < choices.size(); ++i)
    if (choices[i].token == token) return std::uint8_t(i + 1);
  return std::nullopt;
}

// The card's camera line: "MS · OTS · LA · Pan · Gimbal / Left · 35mm · Shallow · Slow Motion".
// Direction joins Movement's equipment as "Equipment / Direction"; Transition is not included.
[[nodiscard]] inline std::string shot_camera_line(const ShotDetails& details) {
  std::string line;
  const auto add = [&](std::string_view text) {
    if (text.empty()) return;
    if (!line.empty()) line += " · ";
    line += text;
  };
  const auto abbreviation = [&](ShotDetail group) {
    const auto* choice = shot_choice(details, group);
    return choice ? choice->abbreviation : std::string_view{};
  };
  add(abbreviation(ShotDetail::size));
  add(abbreviation(ShotDetail::framing));
  add(abbreviation(ShotDetail::angle));
  add(abbreviation(ShotDetail::movement));
  const auto equipment = abbreviation(ShotDetail::equipment);
  const auto direction = abbreviation(ShotDetail::direction);
  if (!equipment.empty() && !direction.empty()) add(std::string(equipment) + " / " + std::string(direction));
  else add(equipment.empty() ? direction : equipment);
  add(abbreviation(ShotDetail::lens));
  add(abbreviation(ShotDetail::focus));
  add(abbreviation(ShotDetail::speed));
  return line;
}

}  // namespace vecto::core
