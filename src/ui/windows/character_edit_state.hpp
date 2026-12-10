#pragma once
// The Character section's working state (retargeting R1; plan section 10.1): the character it
// shows, its active chain, Pick mode and which chains list their parts. Its Attributes instances
// (Group page, Bone page) and the canvas share it: the canvas colours each chain's parts, draws the
// active chain stronger and, while picking, turns a click on a part into an assignment.
// UI state only, never in the document or its history.
#include "vecto/core/character_suggest.hpp"

#include <QtCore/QString>

#include <cstdint>
#include <functional>
#include <optional>
#include <unordered_map>
#include <unordered_set>
#include <vector>

class QObject;
namespace vecto::core { struct EditorServices; }

namespace vecto::ui::windows {

struct CharacterEditState final {
  core::Uuid owner;         // the character the Character section shows; empty while it is hidden
  core::Uuid active_chain;  // the chain the canvas draws stronger and Pick fills
  bool picking{};
  std::unordered_set<core::Uuid> expanded;  // chains whose parts are listed
};
[[nodiscard]] CharacterEditState& character_edit_state();

// The Retarget window's map on the canvas (retargeting R2; plan section 10.4): while it shows a map between
// two defined characters, every paired chain is tinted on both characters in its pair row's colour, the
// hovered and the armed row stronger. While a row is armed, a click on a part of the target pairs the row's
// source chain with the target chain holding that part; a click on a part of the source arms that part's row.
// Arming a row ends the Character section's Pick and the other way round. UI state only, never in the document.
struct RetargetCanvasState final {
  core::Uuid source;   // the map's source character; empty while the window shows no map
  core::Uuid target;   // the map's target character
  core::Uuid hovered;  // source chain of the pair row under the pointer
  core::Uuid armed;    // source chain of the row whose Pick is on
  // Set by the window's map section: pairs `source_chain` with `target_chain` as one undo step and
  // returns the status-bar message.
  std::function<QString(const core::Uuid& source_chain, const core::Uuid& target_chain)> assign;
};
[[nodiscard]] RetargetCanvasState& retarget_canvas_state();
// The window shows the map from `source` to `target`, or no map when either is empty (also when it hides),
// which disarms and forgets the hovered row.
void show_retarget_canvas(const core::Uuid& source, const core::Uuid& target);
void set_retarget_hovered(const core::Uuid& source_chain);
// Arms the row of `source_chain` (empty disarms); arming ends the Character section's Pick.
void set_retarget_armed(const core::Uuid& source_chain);
// A canvas click while a Retarget row is armed, on what `hits` name (the clicked Bone, then the clicked
// object): a part of the target pairs the row with the target chain holding it, a part of the source arms
// the row of the source chain holding it, a part in no chain changes nothing. Returns the status message.
[[nodiscard]] QString pick_retarget_part(const core::Document&, const std::vector<std::optional<core::Uuid>>& hits);
// The status-bar text while a Retarget row is armed.
[[nodiscard]] QString retarget_pick_status(const core::Document&);
// A canvas click picks a part: the Character section's Pick or an armed Retarget row is on.
[[nodiscard]] bool canvas_part_picking();
// The chain of `owner`'s definition holding `part`, or null.
[[nodiscard]] const core::CharacterChain* character_chain_holding(const core::Document&, const core::Uuid& owner,
                                                                  const core::Uuid& part);

// Suggestions shown before Accept, by character.
[[nodiscard]] std::unordered_map<core::Uuid, core::CharacterSuggestion>& pending_character_suggestions();
// What the section shows for the current character: its pending suggestion, else its definition.
[[nodiscard]] const core::CharacterDefinition* shown_character_definition(const core::Document&);

// Canvases listen for state changes; a listener goes away with its `context`.
void listen_character_edit(QObject* context, std::function<void()> changed);
void character_edit_changed();
void set_character_picking(bool on);

// The part of the shown character a canvas click on `hit` means: `hit` or its nearest ancestor among the
// character's candidate parts (Bones, or Groups with children when it has no Bones).
[[nodiscard]] std::optional<core::Uuid> character_part_for(const core::Document&, std::optional<core::Uuid> hit);
// The same for the character `owner`, shown or not.
[[nodiscard]] std::optional<core::Uuid> character_part_for(const core::Document&, const core::Uuid& owner,
                                                           std::optional<core::Uuid> hit);
// The character's parts from `from` down to `to`, both included and in order, when `to` is inside `from`
// (only candidate parts: Bones, or Groups with children); empty otherwise.
[[nodiscard]] std::vector<core::Uuid> character_parts_between(const core::Document&, const core::Uuid& from,
                                                              const core::Uuid& to);
// `parts` (in any order) as one chain: sorted from the top of the hierarchy, with the parts between each
// pair filled in, so a chain's first and last bone are enough.
[[nodiscard]] std::vector<core::Uuid> character_chain_through(const core::Document&, std::vector<core::Uuid> parts);
// Pick, like a chain's Start and End: the first click starts the active chain, a click below its end or above
// its start extends it through every part in between (taking them out of other chains), and a click on a
// part already in it takes that part out. One undo step; returns the status-bar message.
[[nodiscard]] QString pick_character_part(core::EditorServices&, const core::Uuid& part);
// ARGB colour of chain `index`, on the canvas and beside its row.
[[nodiscard]] std::uint32_t character_chain_color(std::size_t index);

}  // namespace vecto::ui::windows
