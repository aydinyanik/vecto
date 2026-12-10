#pragma once
// GAME-020: a Game Character's constraint tags compiled into the runtime's constraint program
// (runtime/spec/format.md, section "Constraints"; docs/plans/game-character-runtime.md 4.5).
// Entries follow the order of Vecto's constraint pass: Bone limits first, then every tag in
// dependency order, top to bottom per owner. Kinds the runtime does not evaluate yet get a
// Refused report row with the reason.
#include "vecto/core/document_primitives.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace vecto::core {
class Document;
}

namespace vecto::application {
struct GameCharacterPlan;

// One weighted target: a node of the plan. Offsets are in the runtime's convention (a
// node's pivot is its local origin).
struct GameCharacterConstraintTarget final {
  std::size_t node{};
  double weight{1};
  double offset_x{}, offset_y{}, offset_rotation{}, offset_scale_x{1}, offset_scale_y{1};
};

// One program entry: the fields of the binary ConstraintRecord, with node indices.
struct GameCharacterConstraint final {
  std::string id;    // the tag's UUID text ("bone_limit:" + the Bone's for a Bone limit)
  std::string name;  // the tag's name for game code
  std::uint32_t kind{};   // vecto_runtime::ConstraintKind
  std::size_t owner{};
  std::uint32_t flags{};  // vecto_runtime::kConstraint*
  double strength{1};
  std::optional<std::size_t> end_bone, end_target, bend_target;
  std::uint32_t axis{};
  std::array<double, 12> params{};
  std::vector<GameCharacterConstraintTarget> targets;
};

struct GameCharacterConstraints final {
  std::vector<GameCharacterConstraint> program;
  std::vector<double> bone_rests;  // per plan node: a Bone's captured rest rotation; 0 otherwise
};

// Compiles the constraint tags of the plan's nodes into `plan.constraints`, adds a report row
// per enabled tag and an external target node per target outside the character. Call after
// the hierarchy is planned and before Actions are converted.
void plan_game_character_constraints(const core::Document&, const core::Uuid& root,
                                     const std::set<std::string>& excluded, GameCharacterPlan& plan);
// The program entry whose Strength `property` addresses, if any (a constraint track).
[[nodiscard]] std::optional<std::size_t> game_character_constraint_track(const GameCharacterPlan&,
                                                                         std::string_view property);
// Turns every constraint tag and Bone limit of `document` off; false when it has none. The
// atlas renders the cutouts in this forward-kinematics rest pose: the runtime applies the
// constraints itself, so an IK stretch or a limit at rest must not be in the images.
bool disable_game_character_constraints(core::Document& document);
// The exporter's JSON with the program and its Strength tracks added, in canonical form.
[[nodiscard]] std::string add_game_character_constraints(const GameCharacterPlan&, std::string json);

}  // namespace vecto::application
