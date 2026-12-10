#pragma once
// Effect commands: live effect stacks (add, duplicate, group, move, enable, edit), effect presets and
// sources, and effect compare and preview.
#include "vecto/core/editor_types.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/evaluator.hpp"
#include "vecto/core/tool_session.hpp"
#include "vecto/core/timeline_session.hpp"
#include "vecto/core/pixel_selection.hpp"
#include "vecto/core/motion_audition.hpp"
#include "vecto/core/motion_path_range.hpp"
#include "vecto/core/keyframe_commit_feedback.hpp"
#include "vecto/core/visibility_ranges.hpp"
#include "vecto/core/editorial.hpp"
#include "vecto/core/document_codec.hpp"
#include "vecto/core/references.hpp"
#include "vecto/core/shape_builder.hpp"
#include "vecto/geometry/pencil_fit.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace vecto::core {
struct LensFlarePresetValues;
enum class LensFlarePresetMode : std::uint8_t;

// Owned by Editor as `effects`; borrows the owning Editor, which outlives it.
class EffectCommands final {
 public:
  explicit EffectCommands(EditorCore& editor) noexcept : editor_(editor) {}
  EffectCommands(const EffectCommands&) = delete;
  EffectCommands& operator=(const EffectCommands&) = delete;
  ActionResult pair_video_denoise(const std::vector<EffectSelection>& effects);
  ActionResult add_dither_palette_source(const std::vector<EffectSelection>& effects);
  ActionResult add_light_ray_occluders(const std::vector<EffectSelection>& effects);
  ActionResult set_lens_blur_preset(const std::vector<EffectSelection>& effects, std::size_t preset);
  // Lens Blur's shapes as Depth of Field aperture artwork.
  ActionResult set_focus_blur_aperture_preset(const std::vector<EffectSelection>& effects, std::size_t preset);
  // Creates a root Null and links its pose into the selected FX light in one undo step.
  ActionResult bind_spectral_light_to_null(const EffectSelection&, const Uuid& light);
  ActionResult add_effect(const Uuid& style_tag_definition_or_owner,
                          EffectType type,
                          std::size_t index = static_cast<std::size_t>(-1),
                          const std::vector<EffectSelection>& selection = {}, bool append_to_group = false);
  ActionResult add_effect(const std::vector<Uuid>& styles_definitions_or_owners,
                          EffectType type);
  ActionResult duplicate_effect(
      const Uuid& style_or_definition, const Uuid& effect,
      std::size_t index = static_cast<std::size_t>(-1));
  ActionResult delete_effect(const Uuid& style_or_definition,
                             const Uuid& effect);
  // Deletes every listed effect in one undo step, like delete_effect for each.
  ActionResult delete_effects(const std::vector<EffectSelection>& effects);
  ActionResult ungroup_effects(const std::vector<EffectSelection>& effects);
  // Appends an empty Step to a (repeating) FX Group and selects it.
  ActionResult add_fx_step(const Uuid& definition, const Uuid& group);
  // FX Graph (fx_graph.hpp, fx_graph_editor.cpp). Adds a filter or Merge node with its
  // member and selects the member. `group_path` names the node group it is made in
  // (fx_graph_groups.hpp); empty adds it at the top level.
  ActionResult add_fx_graph_node(const Uuid& definition, const Uuid& graph, EffectType type, Point position,
                                 const std::vector<Uuid>& group_path = {});
  // Adds an FX or Merge node with its member to object `owner`'s graph `graph`
  // (docs/features/procedural-materials.md, section 4.2) and selects the member.
  ActionResult add_graph_fx_node(const Uuid& owner, const Uuid& graph, EffectType type, Point position);
  // Connects `source` (`output` names an Input node output) into `target`'s image input
  // `port`; no source disconnects it. Refuses non-image wiring and loops. On a value node,
  // `port` is a value input and `source` a value output (connect_fx_graph_value).
  ActionResult connect_fx_graph(const Uuid& definition, const Uuid& graph, const Uuid& target, std::size_t port,
                                const std::optional<Uuid>& source, std::string_view output = {});
  // Replaces the graph (the Node Graph editor's edits): deleted nodes delete their members.
  ActionResult set_fx_graph(const Uuid& definition, const Uuid& graph, NodeGraphTag replacement,
                            bool presentation_only = false);
  // Drives FX parameter `field` (effect.<node>.<field> without the prefix) of filter or
  // Merge node `node` with `source`'s output (a value node, or a control of the graph's
  // Input node); adds the parameter socket when the node has none. No source disconnects
  // the parameter, which removes its socket.
  ActionResult drive_fx_graph_parameter(const Uuid& definition, const Uuid& graph, const Uuid& node,
                                        std::string_view field, const std::optional<Uuid>& source,
                                        std::string_view output = {});
  // Exposes FX parameter `field` of `node` as a new control of the FX Graph, named `name`
  // (empty: the parameter's name), with the parameter's type, range and current value,
  // and drives the parameter with it. A Mode parameter becomes a control choosing among
  // the FX's mode tokens.
  ActionResult expose_fx_graph_parameter(const Uuid& definition, const Uuid& graph, const Uuid& node,
                                         std::string_view field, std::string name = {});
  // Exposes value node `node`'s input `port` as a new control of the FX Graph, named `name`
  // (empty: the input's name), with the input's type, range and current value, and wires it in.
  ActionResult expose_fx_graph_value_input(const Uuid& definition, const Uuid& graph, const Uuid& node,
                                           std::size_t port, std::string name = {});
  ActionResult move_effect(const Uuid& style_or_definition,
                           const Uuid& effect, std::size_t index);
  // Places effects at the anchor (no anchor: the end of the stack, outside groups).
  // `target` names the receiving Style tag, definition or owner (its last Style tag,
  // or a new FX-only one); without it every effect stays in its own stack. Effects
  // from other stacks keep their IDs and animation, and a Style left without fills,
  // strokes and FX loses its tags, as when deleting.
  ActionResult move_effects(const std::vector<EffectSelection>& effects,
                            const std::optional<Uuid>& anchor,
                            bool after, bool inside,
                            const std::optional<Uuid>& target = std::nullopt);
  // Copies effects (with children and animation) into the target Style tag,
  // definition or owner (its last Style tag, or a new private one), then places
  // them like move_effects. Rejects reference cycles.
  ActionResult copy_effects(const std::vector<EffectSelection>& effects,
                            const Uuid& target_style_definition_or_owner,
                            const std::optional<Uuid>& anchor,
                            bool after, bool inside);
  ActionResult set_effect_enabled(const Uuid& style_or_definition,
                                  const Uuid& effect, bool enabled);
  ActionResult set_effect_properties(
      const std::vector<EffectSelection>& effects,
      const EffectProperties& properties,
      std::string label = "Set Effect Properties", bool preserve_shadow_alpha = false);
  ActionResult begin_effect_compare(const std::vector<EffectSelection>& effects, bool mask_preview = false);
  // A menu-hover candidate evaluated without changing authored intent or history.
  ActionResult begin_effect_preview(const Uuid& style_tag_definition_or_owner,
                                    EffectType type,
                                    std::size_t index = static_cast<std::size_t>(-1),
                                    const std::vector<EffectSelection>& selection = {}, bool append_to_group = false);
  // Lens Flare presets (LF-3, docs/features/lens-flare.md): `values` reach every listed
  // Lens Flare FX in `mode` (Keep, Replace or Merge; lens_flare_presets.hpp) in one undo
  // step, with fresh element and group IDs. Look values go through the ordinary keyed
  // edit path; Replace also removes the FX's Lens Flare tracks and occluders.
  ActionResult apply_lens_flare_preset(const std::vector<EffectSelection>& effects,
                                       const LensFlarePresetValues& values, LensFlarePresetMode mode,
                                       std::string label = "Apply Lens Flare Preset");
  // The preset gallery's hover preview: the same result evaluated as an effect compare
  // candidate, without changing authored intent or history. end_effect_compare with
  // effect_compare_token() (or any edit) restores the FX.
  ActionResult begin_lens_flare_preset_preview(const std::vector<EffectSelection>& effects,
                                               const LensFlarePresetValues& values, LensFlarePresetMode mode);
  // A whole candidate document shown in place of the authored one, without changing authored
  // intent or history (Apply Clip's Preview), until any edit or end_effect_compare.
  ActionResult begin_document_preview(Document candidate);
  [[nodiscard]] std::uint64_t effect_compare_token() const noexcept;
  void end_effect_compare(std::uint64_t token);
  void clear_effect_compare_preview();

  // Depth of Field (focus_blur_commands.cpp). The depth under `point` (document
  // coordinates) in the FX's depth units, read from the decoded pixels of its depth Image
  // (explicit or Auto) without GPU readback; nothing off the image, on pixels without
  // depth, or while the image is not decoded yet.
  [[nodiscard]] std::optional<double> focus_blur_depth_at(const EffectSelection& effect, Point point) const;
  // The focus pipette: sets Focus Distance of every listed Depth of Field FX to the depth under
  // `point` (read through the first FX's depth Image) in one undo step, through the ordinary
  // property edit, so it keys when the track is active or Auto Key is on.
  ActionResult focus_blur_focus_at(const std::vector<EffectSelection>& effects, Point point);

 private:
  friend class Editor;
  friend class EditorCore;
  [[nodiscard]] bool effect_compare_context_valid() const noexcept;
  [[nodiscard]] const Document& effect_preview_document() const noexcept;
  EditorCore& editor_;
};

}  // namespace vecto::core
