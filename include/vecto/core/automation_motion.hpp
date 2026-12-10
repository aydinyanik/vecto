#pragma once
// API-023 procedural motion over explicit keys (docs/slices/API-023-motion.md): motion presets on key sides,
// curve presets, profile/handoff edits in one key transaction, Clear Dormant Motion, position-key offsets and
// motion bakes through MotionCommands, with the explicit keys as the Timeline key-selection context. The
// caller's object and key selection never change.
#include "vecto/core/animation.hpp"
#include "vecto/core/animation_procedure.hpp"
#include "vecto/core/automation_commands.hpp"
#include "vecto/core/automation_timeline.hpp"

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

namespace vecto::core {
inline constexpr std::size_t kMotionKeyRefs = 256, kMotionProfileEdits = 64;

// A procedure with optional fields; unset fields come from the base (native defaults or the key's profile).
struct MotionProcedureSpec final {
  std::optional<MotionFamily> family;
  std::optional<MotionDirection> direction;
  std::optional<double> departure, arrival, amount, oscillations, peak_time, tail;
  std::optional<bool> return_crossing;
};
struct MotionConnectionSpec final {
  std::optional<double> left, right;
};
struct MotionProfileEditSpec final {
  TimelineKeyRef key;
  std::optional<MotionProcedureSpec> arrival, departure;
  std::optional<MotionConnectionSpec> connection;
};

enum class MotionEditKind { apply, curve_preset, profiles, clear_dormant, position_offset, bake };
struct MotionEditRequest final {
  MotionEditKind kind{MotionEditKind::apply};
  std::vector<TimelineKeyRef> keys;              // every kind but profiles
  std::optional<MotionProcedureSpec> procedure;  // apply, curve_preset; empty removes / Linear
  MotionKeySide side{MotionKeySide::selected_intervals};  // apply, bake
  std::vector<MotionProfileEditSpec> profiles;   // profiles
  Point offset;                                  // position_offset (world space)
  bool feature_aware{true};                      // bake
  std::optional<double> tolerance;               // bake (feature-aware relative tolerance)
};
struct MotionBakeTrack final {
  Uuid track;
  double first{}, last{};
  std::size_t intervals{}, added_keys{};
};
struct MotionEditReceipt final {
  std::optional<LifecycleRefusal> refusal;
  std::vector<PropertyTargetRefusal> refused;
  std::size_t key_count{}, samples{};  // bake
  std::vector<MotionBakeTrack> tracks; // bake
  bool committed{}, history_recorded{};
  std::string label;
  AutomationState state;
};
}  // namespace vecto::core
