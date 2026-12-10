#pragma once

// GAME-022: per-instance state of controls, pose sets and Path Follow (chunk CTRL). The
// pose sets run inside Instance::pose() after the action or the mixer and before forward
// kinematics; Path Follow runs inside the constraint program (runtime/spec/format.md,
// section "Controls, poses and paths").

#include "vecto_runtime_rig/rig_math.hpp"

#include <cstdint>
#include <string_view>
#include <vector>

namespace vecto_runtime {

class Character;
class Instance;
struct ConstraintRecord;
struct ConstraintTargetRecord;

struct TrackRecord;
class ControlState;

// Index of the control with this name, or kNone.
std::uint32_t find_control(const Character& character, std::string_view name) noexcept;

// The mixer's value slots of this slice, after GAME-020's Strength slots: two per control,
// one per pose, one progress per constraint entry (mixer.cpp).
std::uint32_t control_slot_count(const Character& character) noexcept;
// Whether `track` is a control, pose or progress track; `slot` is then its slot among
// control_slot_count().
bool control_track_slot(const Character& character, const TrackRecord& track, std::uint32_t& slot) noexcept;
double read_control_slot(const Character& character, const ControlState& state, std::uint32_t slot) noexcept;
void write_control_slot(const Character& character, ControlState& state, std::uint32_t slot, double value) noexcept;

// Applies the game's control values, the controls' mappings onto pose weights and the pose
// sets to the instance's local values (called by Instance::pose()).
void run_controls(Instance& instance) noexcept;

// The pose a Path Follow target asks for (Vecto's curve_pose for a static path): `follow` is
// the target's path follow record (ControlState::follow), `from` the owner's incoming world
// channels, `path_frame` the world frame of the path's node (character space). False when
// the target has no path.
bool path_follow_pose(const Character& character, const ConstraintRecord& record, std::uint32_t follow,
                      const rig::Frame& path_frame, const rig::Pose& from, double progress, rig::Pose& to) noexcept;

// Storage of one Instance. prepare() allocates everything once; posing reuses it.
class ControlState final {
 public:
  void prepare(const Character& character);
  // Control values, pose weights and progress back to their stored values (before tracks).
  void reset(const Character& character) noexcept;

  std::vector<double> value;           // per control: x, y
  std::vector<std::uint8_t> set;       // per control: the game set its value
  std::vector<double> set_value;       // per control: x, y the game set
  std::vector<double> weight;          // per pose: rest or track weight
  std::vector<double> progress;        // per constraint target: its entry's progress
  std::vector<std::uint32_t> follow;   // per constraint target: its path follow record, or kNone

  // Scratch of one pose.
  std::vector<double> effective;       // per pose: weight after the control mapping
  std::vector<double> incoming;        // per pose target
  std::vector<double> sum;             // per pose target: the added result, or the added part
  std::vector<double> factor;          // per pose target
  std::vector<double> best;            // per pose target: the largest step weight
  std::vector<double> winner;          // per pose target: the step value
  std::vector<std::uint8_t> active;    // per pose target: an active pose stores it
  std::vector<std::uint8_t> chosen;    // per pose target: a pose won the step
  std::vector<std::uint8_t> neutral;   // per pose target: Neutral is still the best step
  std::vector<std::uint32_t> stamp;    // per pose target: the pose that stores `stored`
  std::vector<double> stored;          // per pose target
};

}  // namespace vecto_runtime
