#pragma once
// GAME-034: bounds, clips and attach points of a Game Character export (runtime/spec/format.md
// section 23; decision D11 rule 2). No new marks: bounds are closed Guide paths inside the
// character, attach points are Nulls without children, clips are objects with Clip children.
// The planner (game_character_plan.cpp) calls the plan functions while it walks the hierarchy;
// the atlas skips the clip scopes the game applies itself; the writer adds the JSON members.
#include "vecto/core/document_primitives.hpp"

#include <cstddef>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace vecto::core {
class Document;
struct EvaluatedPaintScope;
}  // namespace vecto::core

namespace vecto::application {

struct GameCharacterPlan;
struct GameCharacterNode;

// A closed shape in the frame of one plan node: a clip (its parts draw only inside it) or a
// bounds shape (hit tests only).
struct GameCharacterShape final {
  core::Uuid id;  // the Guide path or the clipping object
  std::string name;
  std::size_t node{};
  bool clip{};
  bool even_odd{};
  std::vector<std::vector<core::Point>> contours;  // flattened, in the node's frame
  std::vector<std::size_t> parts;                  // clips: the plan parts they clip
};

struct GameCharacterAttachPoint final {
  core::Uuid id;  // the Null
  std::string name;
  std::size_t node{};
};

struct GameCharacterClips final {
  std::vector<GameCharacterShape> shapes;  // clips first, then bounds (the format's order)
  std::vector<GameCharacterAttachPoint> points;
  [[nodiscard]] bool empty() const noexcept { return shapes.empty() && points.empty(); }
};

// The most points one game clip may have (runtime kMaximumClipPoints).
inline constexpr std::size_t kGameCharacterMaximumClipPoints = 64;

// A Guide object inside the character: its report row, and a bounds shape on `node` when it is
// a closed path or shape. False when `id` is no Guide (the planner goes on as before).
bool plan_game_character_guide(const core::Document& document, GameCharacterPlan& plan, const core::Uuid& id,
                               std::size_t node, const std::set<std::string>& excluded);

// The node `node` the planner just added for `id`: an attach point when `id` is a Null, with or
// without children (D12; not the character root); its row becomes an "Attach point" row.
void plan_game_character_attach_point(const core::Document& document, GameCharacterPlan& plan, const core::Uuid& id,
                                      std::size_t node);

// What an object with Clip children becomes.
enum class GameCharacterClipKind {
  none,       // not a clip: no Clip children, or nothing visible inside
  converted,  // nothing inside moves on its own: rendered into one cutout with the clip
  live,       // a static vector mask over moving content: the game clips
  refused,
};
struct GameCharacterClipVerdict final {
  GameCharacterClipKind kind{GameCharacterClipKind::none};
  std::string reason;  // the report row's sentence
};
[[nodiscard]] GameCharacterClipVerdict game_character_clip_verdict(const core::Document& document,
                                                                   const GameCharacterPlan& plan,
                                                                   const core::Uuid& id);

// The node a Live clip's mask becomes (its own frame, under `parent`); `problem` says why it
// cannot be one (skew).
[[nodiscard]] GameCharacterNode game_character_mask_node(const core::Document& document, const GameCharacterPlan& plan,
                                                         const core::Uuid& id, std::size_t parent,
                                                         std::string& problem);

// After the planner visited a Live clip's content: the clip of the parts from `first_part` on,
// its mask flattened in the frame of `node`. A mask with too many points refuses its row.
void finish_game_character_clip(const core::Document& document, GameCharacterPlan& plan, const core::Uuid& id,
                                std::size_t node, std::size_t first_part);

// A paint scope the game applies itself (a Live clip's Clip children): the atlas neither
// refuses it nor renders it into a cutout.
[[nodiscard]] bool game_character_clip_scope(const GameCharacterPlan& plan, const core::EvaluatedPaintScope& scope);

// Adds members "clips", "bounds" and "attach_points" to the exporter's JSON; returns `json`
// unchanged (byte for byte) when the plan has none.
[[nodiscard]] std::string add_game_character_clips(const GameCharacterPlan& plan, std::string json);

}  // namespace vecto::application
