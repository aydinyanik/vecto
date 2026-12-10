#pragma once
// Mask object commands: create Masks from the selected objects, place (move, copy or
// link) Masks onto objects or onto one FX, FX Group, Fill or Stroke, and make linked
// Masks unique.
#include "vecto/core/action_result.hpp"
#include "vecto/core/document_intents.hpp"
#include "vecto/core/masking.hpp"
#include "vecto/core/fx_branch_source.hpp"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace vecto::core {

class EditorCore;
struct CryptomatteData;
struct EvaluatedScene;

enum class MaskPlacementMode : std::uint8_t { move, copy, link };

// Owned by Editor as `masks`; borrows the owning Editor, which outlives it.
class MaskCommands final {
 public:
  explicit MaskCommands(EditorCore& editor) noexcept : editor_(editor) {}
  MaskCommands(const MaskCommands&) = delete;
  MaskCommands& operator=(const MaskCommands&) = delete;
  // One Alpha Mask per selected eligible object, each the sibling directly below its
  // source, as one undoable action; the new Masks become the selection and their
  // sources are hidden (Show Source restores them).
  ActionResult create_from_selection();
  // Add unassigned Masks to eligible selected owners, optionally targeting the focused FX.
  ActionResult add_to_selection(bool focused_effect = true);
  ActionResult add(const std::vector<Uuid>& owners, std::optional<Uuid> component = {});
  [[nodiscard]] bool can_add(const Uuid& owner, std::optional<Uuid> component = {}) const;
  // `cryptomatte` also sets the Cryptomatte interpretation with that matte list.
  ActionResult set_source(std::optional<Uuid> source, std::optional<FxBranchSource> branch = {}, bool preview = false,
                          std::optional<bool> invert = {}, std::optional<std::vector<std::string>> cryptomatte = {});
  // Shows or hides the (linked) sources of the Masks through their Visibility, as one
  // undoable action; a hidden source still supplies its coverage.
  ActionResult set_source_visible(const std::vector<Uuid>& masks, bool visible);
  // Whether every source of the Masks is shown; nullopt when mixed or none.
  [[nodiscard]] std::optional<bool> source_visible(const std::vector<Uuid>& masks) const;
  // Moves, copies or links (a copy sharing its master's settings and Mask FX) the
  // Masks to `target`; `component` names an FX, FX Group, Fill or Stroke of the target
  // parent's Styles, or none for the parent's output. Moves keep each Mask's world
  // placement. One undoable action; the placed Masks become the selection unless
  // `keep_selection` (drops onto the selected object's Fill or Stroke swatches).
  ActionResult place(const std::vector<Uuid>& masks, const HierarchyTarget& target,
                     std::optional<Uuid> component, MaskPlacementMode mode = MaskPlacementMode::move,
                     bool keep_selection = false);
  // Gives the linked Masks their master's shared settings, keyed tracks and Mask FX.
  ActionResult make_unique(const std::vector<Uuid>& masks);
  // The canvas Transform | Mask mode for selected Masks (editor session state, not
  // document or history). Selecting Masks turns it on; Transform, once chosen, holds while
  // they stay selected. In Mask mode, while only Masks are selected, the canvas shows each
  // selected Mask's own coverage with `display()`.
  [[nodiscard]] bool mask_mode() const noexcept { return mask_mode_; }
  void set_mask_mode(bool enabled);
  [[nodiscard]] MaskDisplay display() const noexcept { return display_; }
  void set_display(MaskDisplay display);
  // Shows each selected Mask's whole target stack (All Masks) instead of the Mask alone.
  [[nodiscard]] bool combined() const noexcept { return combined_; }
  void set_combined(bool combined);
  // Retargets the evaluator's coverage display before an evaluation (true when it
  // changed); sync_selection_preview() also evaluates, after a selection-only change.
  bool update_selection_preview();
  void sync_selection_preview();

  // Cryptomatte picking. The layer a Cryptomatte Mask reads, found in the published
  // `scene`, with the map from canvas world points to its pixel coordinates.
  struct CryptomatteLayer {
    std::shared_ptr<const CryptomatteData> data;
    AffineTransform world_to_pixel;
  };
  [[nodiscard]] std::optional<CryptomatteLayer> cryptomatte_layer(const EvaluatedScene& scene, const Uuid& mask) const;
  // The name covering most of the layer pixel under `world` (manifest name, else its `<hex>` id).
  [[nodiscard]] std::optional<std::string> cryptomatte_name_at(const EvaluatedScene& scene, const Uuid& mask,
                                                               Point world) const;
  // A click replaces the matte list with the name, Shift adds it, Alt removes it.
  enum class MattePick : std::uint8_t { replace, add, remove };
  // `mask`'s (shared) matte list after picking `name`.
  [[nodiscard]] std::vector<std::string> picked_mattes(const Uuid& mask, const std::string& name, MattePick pick) const;
  [[nodiscard]] std::vector<std::string> picked_mattes(const Uuid& mask, const std::vector<std::string>& names,
                                                       MattePick pick) const;
  // Picks `name` in every Mask as one undoable edit of mask.mattes (keyed like any edit).
  ActionResult pick_matte(const std::vector<Uuid>& masks, const std::string& name, MattePick pick);
  // Picks several names at once (a Matte List group), as one undoable edit.
  ActionResult pick_mattes(const std::vector<Uuid>& masks, const std::vector<std::string>& names, MattePick pick);
  // Sets the matte lists of the Masks (their shared owners) as one undoable edit.
  ActionResult set_mattes(const std::vector<Uuid>& masks, const std::vector<std::string>& mattes);
  // Shows what picking `name` would give, without editing; nullopt clears the preview. Returns
  // whether the preview changed (the caller evaluates).
  bool preview_matte(const std::vector<Uuid>& masks, const std::optional<std::string>& name, MattePick pick);
  // Whether a pick preview is shown; leaving Mask mode or changing the selection clears it.
  [[nodiscard]] bool matte_previewing() const noexcept { return !matte_preview_.empty(); }

 private:
  EditorCore& editor_;
  bool mask_mode_{};
  MaskDisplay display_{MaskDisplay::heat_map};
  std::vector<Uuid> previewing_;
  std::vector<Uuid> mask_selection_;  // the Masks-only selection Mask mode last opened for
  MaskDisplay previewed_display_{MaskDisplay::none};
  bool combined_{};
  bool previewed_combined_{};
  bool previewed_cryptomatte_{};
  std::vector<std::pair<Uuid, std::vector<std::string>>> matte_preview_;
  // Retargets the evaluator's pick preview (no evaluation); true when it changed.
  bool set_matte_preview(std::vector<std::pair<Uuid, std::vector<std::string>>> preview);
};

}  // namespace vecto::core
