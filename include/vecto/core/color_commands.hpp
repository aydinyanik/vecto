#pragma once
// Color commands: the shared color edit path (values, components, exposure, sampled RGB) and the
// document's color management (editing and CMYK profiles, proof setup, blend-mode space).
#include "vecto/core/editor_types.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/color_component_animation.hpp"

#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace vecto::core {

// Transient hue for chroma edits whose destination RGB has no meaningful hue.
struct ColorComponentHueHint final {
  AnimationPropertyAddress color;
  double hue;
};

// Owned by Editor as `colors`; borrows the owning Editor, which outlives it.
class ColorCommands final {
 public:
  explicit ColorCommands(EditorCore& editor) noexcept : editor_(editor) {}
  ColorCommands(const ColorCommands&) = delete;
  ColorCommands& operator=(const ColorCommands&) = delete;
  // Screen sampling edits RGB only, preserving each captured generator's alpha.
  ActionResult stream_generated_color_rgb(std::string_view property, Color sampled);
  // Per-target displayed Color snapshots; relative previews share the active transaction.
  ActionResult stream_color_exposure(const Document& source, const std::vector<AnimationSample>& starts, double stops);
  // Gesture source preserves companion channels even when a preview becomes achromatic.
  // Hue hints never replace meaningful hues or enabled hue-channel samples.
  ActionResult edit_color_component(const std::vector<AnimationPropertyAddress>& colors, ColorAnimationComponent,
      double value, const Document* component_source = nullptr,
      std::span<const ColorComponentHueHint> powerless_hues = {});
  ActionResult edit_color_values(const std::vector<AnimationSample>&, std::string label, const Document* source = nullptr,
      std::optional<std::pair<ColorAnimationComponent, double>> component = {}, const Document* component_source = nullptr,
      std::span<const ColorComponentHueHint> powerless_hues = {});
  // ICC-008 Convert CMYK profile: re-derives inks to keep appearance (one undo record).
  ActionResult convert_cmyk_profile(IccProfileRef);
  // Domain of every blend-mode formula: one undoable document edit.
  ActionResult set_blend_mode_space(BlendModeSpace);
  // Document compositing precision (canvas/output target): one undoable document edit.
  ActionResult set_compositing_precision(CompositingPrecision);
  // Object precision override (empty: Inherit) of each object's offscreen work: one undo record.
  ActionResult set_object_precision(const std::vector<Uuid>& ids, std::optional<CompositingPrecision>);
  // Convert 3D Rendering Space: one undoable document edit. Refused, changing nothing,
  // when a 3D material or light color (authored or keyed) lies outside the new space.
  ActionResult convert_rendering_space(RenderingSpace);
  // ICC-008 Assign CMYK profile: keeps every ink number (one undo record).
  ActionResult set_cmyk_profile(IccProfileRef);
  // ICC-004 saved soft-proof setup: one undoable document edit (view configuration,
  // no evaluation or export change).
  ActionResult set_proof_setup(ProofSetup);
  // One undoable command over every document-owned color and color key; placed
  // image sources keep their own interpretation.
  ActionResult change_document_color_profile(ColorProfile, ColorProfileChange);
  // Document editing profile; existing colors keep their tagged interpretation.
  ActionResult set_document_color_profile(ColorProfile);
  // Null targets edit the transaction's captured targets or the selection.
  std::optional<ActionResult> edit_color_properties(const std::vector<PropertyEdit>&, std::string label,
                                                    const std::vector<Uuid>* targets = nullptr);
 private:
  friend class Editor;
  friend class EditorCore;
  EditorCore& editor_;
};

}  // namespace vecto::core
