#pragma once
// Document swatch commands (SWATCH-001..003): swatches and groups, linking and applying them,
// gradient swatches and swatch libraries.
#include "vecto/core/editor_types.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/swatch.hpp"
#include "vecto/core/swatch_exchange.hpp"

#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace vecto::core {

// Owned by Editor as `swatches`; borrows the owning Editor, which outlives it.
class SwatchCommands final {
 public:
  explicit SwatchCommands(EditorCore& editor) noexcept : editor_(editor) {}
  SwatchCommands(const SwatchCommands&) = delete;
  SwatchCommands& operator=(const SwatchCommands&) = delete;
  // SWATCH-001 document swatches. Each command is one undo record across all of
  // its targets. Linked fields edited through the shared color path (picker,
  // component and exposure edits) edit their swatch instead; a mixed selection
  // (different swatches, or linked plus local) is made unique before the edit.
  ActionResult create_swatch(std::string name, Color color, SwatchType type = SwatchType::global,
                             const Uuid& group = {}, Uuid* created = nullptr);
  ActionResult create_swatch_group(std::string name, Uuid* created = nullptr);
  ActionResult rename_swatch(const Uuid& swatch, std::string name);
  ActionResult rename_swatch_group(const Uuid& group, std::string name);
  ActionResult set_swatch_group_collapsed(const Uuid& group, bool collapsed);
  ActionResult duplicate_swatch(const Uuid& swatch, Uuid* created = nullptr);
  ActionResult move_swatch(const Uuid& swatch, const Uuid& group, std::size_t index);
  // In-use global swatches leave local copies of their resolved value.
  ActionResult delete_swatches(const std::vector<Uuid>& swatches);
  ActionResult delete_swatch_group(const Uuid& group, bool delete_members);
  // Global -> Plain makes every use local with its resolved value.
  ActionResult set_swatch_type(const Uuid& swatch, SwatchType type);
  // Base value, or the swatch's active/Auto Key track at the current frame. Inside
  // a picker transaction this previews continuously and cancels with it.
  ActionResult edit_swatch_color(const std::vector<Uuid>& swatches, Color color);
  // Picker transaction for panel swatch editing; needs no object selection.
  ActionResult begin_swatch_edit(const std::vector<Uuid>& swatches);
  // Link (Global/Spot) or copy (Plain, or forced) onto color addresses. Ineligible
  // targets are skipped; the result message reports the skipped count.
  ActionResult apply_swatch(const Uuid& swatch, const std::vector<AnimationPropertyAddress>& targets,
                            SwatchApplyMode mode = SwatchApplyMode::automatic);
  // Ctrl+Alt sampling: links `targets` to the solid color at `source` in one undo record.
  // A source linked to a Global/Spot swatch shares it; otherwise a new Global swatch is
  // made from the source's value and both the source and the targets link to it
  // (`created` names that new swatch). Animated or ineligible sources are refused.
  ActionResult link_colors(const AnimationPropertyAddress& source, const std::vector<AnimationPropertyAddress>& targets,
                           Uuid* created = nullptr);
  ActionResult make_swatch_links_unique(const std::vector<AnimationPropertyAddress>& targets);
  ActionResult replace_swatch(const Uuid& from, const Uuid& to);
  // Document Colors "Convert to Global": links every unlinked use of the exact value.
  ActionResult convert_color_to_global_swatch(Color color, std::string name, Uuid* created = nullptr);
  ActionResult apply_swatch_sort_order(SwatchSort sort);
  // Committed color outside the shared edit path (e.g. a sampler). No undo record.
  void note_recent_color(Color color);
  // Records committed colors as recent swatch colors (merged into an active transaction).
  void note_recent_colors(const std::vector<AnimationSample>& values);
  // SWATCH-002 gradient swatches: stops only (fresh stop ids). Gradient swatches
  // apply through apply_swatch onto gradient fields or Fill/Stroke colors.
  ActionResult create_gradient_swatch(std::string name, std::vector<GradientStop> stops,
                                      SwatchType type = SwatchType::global, const Uuid& group = {},
                                      Uuid* created = nullptr);
  // Whole-stop edit: base stops, or active/Auto Key stop tracks at the current frame.
  // Linked stop colors keep their base; removing an animated stop is refused.
  ActionResult edit_swatch_stops(const Uuid& swatch, std::vector<GradientStop> stops,
                                 std::string label = "Edit Gradient Swatch");
  // One stop color through the shared color path (Auto Key, active tracks, and a
  // stop linked to a color swatch edits that swatch).
  ActionResult edit_swatch_stop_color(const Uuid& swatch, const Uuid& stop, Color color);
  // SWATCH-003 exchange and libraries. Copies swatches from another document (ASE
  // import, paste, library use) in one undo record (transfer_swatches semantics).
  ActionResult import_swatches(const Document& source, std::vector<Uuid> ids, std::string source_label,
                               std::string library = {}, std::string label = "Import Swatches",
                               SwatchTransfer* transfer = nullptr);
  // Update from Library (manual): value, type and animation of library-sourced swatches.
  ActionResult update_swatches_from_library(const std::vector<Uuid>& swatches,
                                            const std::filesystem::path& directory);
  // Library edits save the library file immediately and record one undo step in
  // this document's history. Undo/redo refuses, stating why, when another document
  // changed an affected library entry since; it never overwrites the newer edit.
  // `source_label` names this document for library name collisions.
  ActionResult add_swatches_to_library(const std::vector<Uuid>& swatches, const std::filesystem::path& file,
                                       std::string source_label = {});
  // Save to Library: pushes library-sourced document swatches to their entries.
  ActionResult save_swatches_to_library(const std::vector<Uuid>& swatches, const std::filesystem::path& directory);
  ActionResult remove_library_swatches(const std::filesystem::path& file, const std::vector<Uuid>& entries);
  // Gradient edits on linked fields edit their common swatch: `edit` runs on a
  // scratch copy whose first entry holds the swatch stops. nullopt: none linked.
  std::optional<ActionResult> route_linked_gradient(const std::vector<AppearanceEntrySelection>& entries, bool path,
      std::string label, const std::function<bool(Document&, const AppearanceEntrySelection&)>& edit);
  // Adds one stop at `offset` to each gradient field, inside the caller's transaction.
  // Fields linked to one swatch share a single new stop on it. `added` receives the new
  // stops' color addresses, so the same transaction can link them to a color swatch.
  ActionResult add_gradient_field_stops(const std::vector<AnimationPropertyAddress>& fields, double offset, Color color,
                                        std::vector<AnimationPropertyAddress>& added);
  // Library side of undo (redo = false) or redo of the newest history entry.
  ActionResult replay_library_edit(bool redo);
 private:
  friend class Editor;
  friend class EditorCore;
  ActionResult library_edit_action(std::string label, const std::filesystem::path& file,
      const std::function<std::optional<std::vector<Uuid>>(Document& library, std::string& error)>& edit);
  // A solid Stroke target first gets its gradient kind (an along-path gradient),
  // as a solid Fill becomes linear, in the same undo record.
  ActionResult apply_gradient_swatch(const Uuid& swatch, const std::vector<AnimationPropertyAddress>& targets,
                                     SwatchApplyMode mode);
  ActionResult apply_gradient_swatch_fields(const Uuid& swatch, const std::vector<AnimationPropertyAddress>& targets,
                                            SwatchApplyMode mode);
  // Swatch commands merge into an active transaction (hover preview, picker
  // session) instead of being refused; outside one they are structural actions.
  ActionResult swatch_action(std::string label, const std::function<bool()>& mutation);
  EditorCore& editor_;
};

}  // namespace vecto::core
