#pragma once
// GAME-022: a Game Character's controls, Poses tags, Path Follow paths and Link Property tags
// for the runtime's chunk CTRL (runtime/spec/format.md, section "Controls, poses and paths";
// docs/plans/game-character-runtime/export-classification.md). Controller Nulls (Slider and 2D
// Region) become controls the game sets; Poses tags become pose sets; a Link Property from a
// control's value to a pose weight is Live; other Link Property tags on rig properties are
// Baked per Action frame or Refused with a reason.
#include "vecto/core/document_primitives.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace vecto::core {
class Document;
struct AnimationSource;
struct AnimationTrack;
struct ConstraintTag;
struct EvaluatedScene;
}  // namespace vecto::core

namespace vecto::application {
struct GameCharacterAction;
struct GameCharacterConstraint;
struct GameCharacterPlan;

// A Slider (`region` false) or 2D Region controller Null.
struct GameCharacterControl final {
  std::string id;       // the Null's UUID text
  std::string name;     // the Null's name, for game code
  std::string node_id;  // its node
  bool region{};
  std::array<double, 2> value{}, minimum{0, 0}, maximum{1, 1}, neutral{};
  double step{};
};

// One channel a pose set changes: a node channel (vecto_runtime::Channel 0 to 5) or a slot's
// visibility, with its Neutral in the runtime's convention.
struct GameCharacterPoseTarget final {
  std::string target_id;  // node id, or slot (part) id
  bool slot{};
  std::uint32_t channel{};
  std::uint32_t blend{};  // vecto_runtime::PoseBlend
  double neutral{};
};

struct GameCharacterPose final {
  std::string id, name;
  double weight{};
  // A Live control mapping (vecto_runtime::PoseRecord): control index, axis, mode, then input
  // range, straight curve ends and output range.
  std::optional<std::size_t> control;
  std::uint32_t axis{}, mode{};
  std::array<double, 6> mapping{};
  std::vector<std::pair<std::size_t, double>> values;  // target index, value
};

struct GameCharacterPoseSet final {
  std::string id, name;
  double strength{1};
  std::vector<GameCharacterPoseTarget> targets;
  std::vector<GameCharacterPose> poses;
};

// The path a Path Follow target follows: a polyline in its node's frame (x, y, normalized
// length, unit tangent x, y).
struct GameCharacterPath final {
  std::string id, name;
  std::string node_id;
  std::string constraint_id;  // the Path Follow tag
  std::size_t target{};       // the target's position among the entry's targets
  bool closed{};
  std::vector<std::array<double, 5>> points;
};

struct GameCharacterControlKey final {
  double frame{}, value{};
  bool step{};
};

// A control's value, a pose's weight or a Path Follow entry's progress over one Action.
struct GameCharacterControlTrack final {
  std::uint32_t target_kind{};  // vecto_runtime: kControlTargetKind, kPoseTargetKind or kConstraintTargetKind
  std::string target_id;        // control, pose or constraint id
  std::uint32_t channel{};
  std::vector<GameCharacterControlKey> keys;
};

// A Link Property tag baked per Action frame: the pose weight it drives becomes keys.
struct GameCharacterBakedLink final {
  core::Uuid owner, tag;
  std::string target;  // the written property (the pose weight address)
  bool second{};       // the Y axis of a whole-vector link
  std::string pose_id;
};

struct GameCharacterControls final {
  std::vector<GameCharacterControl> controls;
  std::vector<GameCharacterPoseSet> pose_sets;
  std::vector<GameCharacterPath> paths;
  std::vector<GameCharacterBakedLink> baked;
  std::map<std::string, std::vector<GameCharacterControlTrack>> tracks;  // per Action id
};

// Plans controls, pose sets and Link Property tags of the plan's nodes into `plan.controls`,
// with a report row each. Call after plan_game_character_constraints, before Actions.
void plan_game_character_controls(const core::Document&, const core::Uuid& root, const std::set<std::string>& excluded,
                                  GameCharacterPlan& plan);
// Compiles a Path Follow tag into `entry` and its paths into `plan.controls`; returns a
// refusal reason, or empty when it is Live (called by the constraint compiler).
[[nodiscard]] std::string compile_game_character_path_follow(const core::Document&, const core::ConstraintTag&,
                                                             std::size_t owner, GameCharacterPlan& plan,
                                                             GameCharacterConstraint& entry);
// Converts a control value, pose weight or Path Follow progress track of an Action. Empty
// when the track is none of them; else "" when converted or a refusal reason.
[[nodiscard]] std::optional<std::string> convert_game_character_control_track(const core::Document&,
                                                                              GameCharacterPlan& plan,
                                                                              const core::AnimationTrack& track,
                                                                              const core::AnimationSource& source,
                                                                              bool& sampled);
// Writes the Baked Link Property tags of an Action as keys at every Action frame; returns a
// refusal reason or empty.
[[nodiscard]] std::string bake_game_character_links(const core::Document&, GameCharacterPlan& plan,
                                                    const core::AnimationSource& source, GameCharacterAction& action);
// Whether an evaluated scene draws nothing of `part` (a pose hid it: the evaluated document
// keeps the objects' own visibility, the scene draws the pose).
[[nodiscard]] bool game_character_hidden(const core::EvaluatedScene&, const core::Document&, const core::Uuid& part);
// The exporter's JSON with chunk CTRL, the path attachments and their tracks added.
[[nodiscard]] std::string add_game_character_controls(const GameCharacterPlan&, std::string json);

}  // namespace vecto::application
