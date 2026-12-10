#pragma once

// GAME-021: stateful constraints — Spring, Delay and Spring Chain (runtime/spec/format.md,
// section 14.6). Unlike the other entries of the constraint program they remember the
// motion: each Instance keeps their state, steps it forward on a fixed rate (at most 1/240 s
// per step, the same substep functions Vecto's history uses, runtime/rig secondary_math)
// and resets it on spawn, on request or on a teleport. The game tells it how much time
// passed (advance) and where the character stands in its world (set_placement), so hair,
// tails and antennae swing when gameplay moves the character, not only from the action.

#include "vecto_runtime/constraint_format.hpp"
#include "vecto_runtime_rig/secondary_math.hpp"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace vecto_runtime {

class Character;
class Instance;

// Kind numbers 16, 17 and 18 (ConstraintKind::spring, delay, spring_chain); 7 to 15 are
// left to other kinds.
[[nodiscard]] bool is_stateful_constraint(std::uint32_t kind) noexcept;

// ConstraintRecord::params of the stateful kinds.
namespace stateful_param {
inline constexpr std::uint32_t frequency = 0;  // Spring: Hz
inline constexpr std::uint32_t damping = 1;    // ratio, 1 = critical
inline constexpr std::uint32_t max_distance = 2;
inline constexpr std::uint32_t max_angle = 3;  // degrees
inline constexpr std::uint32_t delay = 0;      // Delay: seconds
inline constexpr std::uint32_t frequency_root = 0;  // Spring Chain, 0 to 11 in this order
inline constexpr std::uint32_t frequency_tip = 1;
inline constexpr std::uint32_t damping_root = 2;
inline constexpr std::uint32_t damping_tip = 3;
inline constexpr std::uint32_t gravity_root = 4;  // units/s²
inline constexpr std::uint32_t gravity_tip = 5;
inline constexpr std::uint32_t max_angle_root = 6;  // degrees, 0 = none
inline constexpr std::uint32_t max_angle_tip = 7;
inline constexpr std::uint32_t gravity_angle = 8;  // degrees from +X toward +Y
inline constexpr std::uint32_t drag = 9;           // per second
inline constexpr std::uint32_t stretch = 10;       // 0 to 1
inline constexpr std::uint32_t pre_roll = 11;      // seconds
}  // namespace stateful_param

// Checks a stateful record (the rest of the entry rules are in constraint_validate.cpp).
// Returns an empty text when it is valid.
[[nodiscard]] const char* stateful_constraint_problem(const Character& character,
                                                      const ConstraintRecord& record) noexcept;

// What a stateful entry reads from and changes in the pose being built. The constraint
// program's interpreter implements it.
class ConstraintHost {
 public:
  // A node's world (joint) frame and its parent's (identity for a root), character space.
  virtual rig::Frame host_joint(std::uint32_t node) const noexcept = 0;
  virtual rig::Frame host_parent_world(std::uint32_t node) const noexcept = 0;
  // A node's rotation channel (degrees) and a bone's stretch.
  virtual double host_rotation(std::uint32_t node) const noexcept = 0;
  virtual double host_stretch(std::uint32_t node) const noexcept = 0;
  // Moves a node's world by `delta` (character space), with everything below it.
  virtual bool host_prepend_world(std::uint32_t node, const rig::Frame& delta) noexcept = 0;
  // Turns a node about its pivot in its parent frame, and multiplies a bone's stretch.
  virtual void host_turn(std::uint32_t node, double radians) noexcept = 0;
  virtual void host_stretch_by(std::uint32_t node, double factor) noexcept = 0;

 protected:
  ~ConstraintHost() = default;
};

// The secondary motion of one Instance: the state of its stateful entries and the game's
// settings for them. Instance::secondary_motion() returns it.
class SecondaryMotion final {
 public:
  // Time that passed since the previous pose, in seconds; the next pose steps it. Calls
  // add up. One pose steps at most 0.25 s; a longer pause loses the rest.
  void advance(double seconds) noexcept;
  // The next pose starts every stateful entry at rest on its incoming pose, after the
  // pre-roll (as on spawn). Use it after moving the character by a jump.
  void reset() noexcept {
    reset_ = true;
  }
  // Seconds a Spring Chain holds its first pose before it starts (so it hangs settled under
  // gravity) on spawn and on every reset; negative uses each chain's own Pre-roll.
  void set_preroll(double seconds) noexcept {
    preroll_ = seconds;
  }
  double preroll() const noexcept {
    return preroll_;
  }
  // Gravity of a Spring Chain points along its Gravity Angle in character space (it turns
  // with the character), or with this on, in the game world (it stays down when the
  // character rotates).
  void set_world_gravity(bool on) noexcept {
    world_gravity_ = on;
  }
  bool world_gravity() const noexcept {
    return world_gravity_;
  }
  // Where the character stands: character space to the game world, x' = a x + c y + tx,
  // y' = b x + d y + ty. World-space entries simulate there, so moving the character swings
  // them. A move farther than the teleport distance resets them (0, the default, never).
  void set_placement(double a, double b, double c, double d, double tx, double ty) noexcept;
  void set_teleport_distance(double distance) noexcept {
    teleport_distance_ = distance > 0 ? distance : 0;
  }
  double teleport_distance() const noexcept {
    return teleport_distance_;
  }
  // Whether the character has stateful entries.
  bool active() const noexcept {
    return !entries_.empty();
  }

 private:
  friend class Instance;
  friend class SecondaryStepper;
  friend void run_stateful_constraint(SecondaryMotion& motion, const Character& character, ConstraintHost& host,
                                      std::uint32_t index, const ConstraintRecord& record, double strength) noexcept;

  struct Entry {
    std::uint32_t kind = 0;
    double rate = rig::kSecondaryRate;  // fixed steps per second
    bool rested = false;
    double phase = 0;  // steps since the last step, in [0, 1)
    double position[5] = {};
    double velocity[5] = {};
    double target[5] = {};    // the incoming pose at the last step
    double from[5] = {};      // the incoming pose at the last pose
    double from_velocity[5] = {};  // its velocity over the last pose's time
    std::size_t first = 0;    // Delay: ring slots; Spring Chain: joints
    std::size_t count = 0;    // ring capacity, or joints (bones + 1)
    std::size_t head = 0;     // Delay: the newest slot
    std::size_t filled = 0;   // Delay: slots in use
    std::size_t bones = 0;    // Spring Chain: index of its first bone in bones_
  };

  void prepare(const Character& character);
  void finish_pose() noexcept {
    pending_ = 0;
    reset_ = false;
  }

  std::vector<std::uint32_t> entry_of_;  // per program entry: its Entry, or kNone
  std::vector<Entry> entries_;
  std::vector<double> ring_;  // Delay: 5 channels per slot
  // Spring Chain: per joint.
  std::vector<rig::Vec2> joints_, velocities_, start_, targets_, from_joints_, goal_, scratch_joints_,
      scratch_velocities_, steps_;
  // Spring Chain: per segment.
  std::vector<std::uint32_t> bones_;
  std::vector<rig::ChainSegment> segments_;
  std::vector<double> low_, high_, rotations_, stretches_, incoming_;

  double pending_ = 0;
  bool reset_ = true;
  double preroll_ = -1;
  bool world_gravity_ = false;
  double teleport_distance_ = 0;
  bool placed_ = false;
  rig::Frame placement_;
};

// Runs program entry `index`, a stateful one, on the pose `host` is building (called by the
// constraint program's interpreter).
void run_stateful_constraint(SecondaryMotion& motion, const Character& character, ConstraintHost& host,
                             std::uint32_t index, const ConstraintRecord& record, double strength) noexcept;

}  // namespace vecto_runtime
