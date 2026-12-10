#pragma once

#include "vecto/core/color.hpp"
#include "vecto/core/paint_field_brush.hpp"
#include "vecto/core/paint_layer_stroke.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <utility>
#include <functional>

namespace vecto::ui::windows {

// Drawings with Lines and Color sublayers (docs/features/fill.md): which one the
// Paint Layer brush and eraser work on. Selected Layer follows the selection.
enum class PaintOn : std::uint8_t { selected, lines, areas, both };

// Transient Paint Field brush settings, shared by the canvas tool, the quick
// settings bar and the inspector for this session. Radius is in document units;
// strokes store it converted to the Field's local space when painted.
struct PaintFieldBrush final {
  core::PaintFieldBrushMode mode{core::PaintFieldBrushMode::paint};
  double radius{24.0};
  double hardness{0.5};
  double strength{1.0}; // Per-stroke cap (Paint/Erase) or blur amount.
  double flow{0.25};    // Build-up per dab; low Flow paints gradually like an airbrush.
  double detail{2.0};   // Smallest grid cell in document units.
  bool pressure_size{true};
  bool pressure_strength{};
  bool aliased{};                  // Paint Layers: whole-pixel sizes and hard pixel edges (pixel art)
  core::Color color{0, 0, 0, 255}; // Paint Layer ink; Paint Fields are scalar.
  // Global swatch the ink was picked from: fills link to it. Any other ink color forgets it.
  core::Uuid swatch{};
  // Paint Layer modes, separate from the scalar Field modes.
  core::PaintStrokeMode layer_mode{core::PaintStrokeMode::paint};
  double blur_size{4.0};           // Blur/Sharpen radius in document units
  core::PaintTonalRange tonal_range{core::PaintTonalRange::midtones};
  bool build_up{true};             // Dodge/Burn: scrubbing within one stroke keeps adding
  bool sample_all_layers{};        // Blur/Sharpen/Smudge/Clone Stamp/mixing also read what is below the layer
  bool clone_aligned{true};        // Clone Stamp: the source follows the brush across strokes
  double clone_overlay{0.5};       // Clone Stamp: how solid the hover preview is; 0 hides it
  core::PaintLiquifyTool liquify_tool{core::PaintLiquifyTool::forward_warp};
  core::PaintHealType heal_type{core::PaintHealType::content_aware};
  core::PaintHealBlend heal_blend{core::PaintHealBlend::normal};
  double heal_diffusion{5};        // Spot Healing: 1 keeps the source's tone, 7 fully adapts it
  bool paint_through_pose{};       // A cel under a Rig Binding stays posed; strokes map back to its rest pixels
  PaintOn paint_on{PaintOn::selected};
  friend bool operator==(const PaintFieldBrush&, const PaintFieldBrush&) = default;
};

PaintFieldBrush& paint_field_brush();

// Notified after any brush change so every brush control shows the same state.
std::function<void()>& paint_field_brush_changed();

void set_paint_field_brush(PaintFieldBrush brush);

// The tablet's eraser end keeps its own radius and hardness. While it is in use
// the shared brush holds them, so every brush control shows the eraser's size,
// and strokes erase whatever the selected mode.
[[nodiscard]] bool paint_field_eraser_end();
void set_paint_field_eraser_end(bool eraser);
// The brush mode before modifiers, with the eraser end applied.
[[nodiscard]] core::PaintFieldBrushMode paint_field_base_mode();

// The Paint Layer mode before modifiers, with the eraser end applied.
[[nodiscard]] core::PaintStrokeMode paint_layer_base_mode();

inline constexpr std::array<const char*, 10> kPaintLayerModeLabels{"Paint", "Erase", "Blur", "Sharpen", "Smudge", "Dodge", "Burn", "Clone Stamp", "Liquify", "Spot Healing"};
// The undo label of a Paint Layer stroke in each mode.
inline constexpr std::array<const char*, 10> kPaintLayerModeActions{"Paint", "Erase Paint", "Blur Paint", "Sharpen Paint",
                                                                    "Smudge Paint", "Dodge", "Burn", "Clone Stamp", "Liquify", "Spot Healing"};
inline constexpr std::array<const char*, 3> kPaintHealTypeLabels{"Content-Aware", "Proximity Match", "Create Texture"};
inline constexpr std::array<const char*, 8> kPaintHealBlendLabels{"Normal", "Replace", "Multiply", "Screen", "Darken", "Lighten", "Color", "Luminosity"};
inline constexpr std::array<const char*, 6> kPaintLiquifyToolLabels{"Forward Warp", "Reconstruct", "Twirl", "Pucker", "Bloat", "Push Left"};
// Ctrl runs a Liquify tool the opposite way: Forward Warp <-> Reconstruct, Pucker <-> Bloat;
// Twirl and Push Left keep their tool and change direction.
[[nodiscard]] core::PaintLiquifyTool paint_liquify_tool_for_control(core::PaintLiquifyTool tool, bool control) noexcept;
// Ctrl+Shift blurs, except in Liquify; Ctrl switches to the opposite mode: Paint <-> Erase, Blur <-> Sharpen,
// Dodge <-> Burn. Shift alone keeps the mode: it draws straight lines.
core::PaintStrokeMode paint_layer_mode_for_modifiers(core::PaintStrokeMode base, bool shift, bool control) noexcept;

// Viewport color for the selected Paint Field's values. Session display state
// only; Red matches the Field Heat Map.
inline constexpr std::array<std::pair<const char*, std::uint32_t>, 7> kPaintFieldOverlayColors{{
    {"Red", 0xFFFF2020u}, {"Orange", 0xFFFF8A1Au}, {"Yellow", 0xFFFFD21Au}, {"Green", 0xFF2FD05Au},
    {"Cyan", 0xFF20C8FFu}, {"Blue", 0xFF3A6BFFu}, {"Magenta", 0xFFE83AE0u}}};
std::size_t& paint_field_overlay_color();

// How solid the weight overlay of a Weighted Rig Binding is, 0 to 1. Session display
// state only, never part of the document.
inline constexpr double kRigWeightOverlayDefaultOpacity = 0.95;
double& rig_weight_overlay_opacity();
// Whether weight strokes also paint the partner Bone across the mirror line. A tool
// preference like the brush, never part of the document.
bool& rig_weight_mirror_enabled();

// Brush modes offered in the UI; Pinch is Inflate's subtract mode.
inline constexpr std::array<const char*, 5> kPaintFieldBrushModeLabels{"Paint", "Erase", "Blur", "Grab", "Inflate"};

// Ctrl+Shift blurs (Smooth on Bone Weights); Shift alone keeps the mode and draws
// straight lines. Ctrl is the subtract mode: Paint <-> Erase and Inflate -> Pinch.
core::PaintFieldBrushMode paint_field_mode_for_modifiers(core::PaintFieldBrushMode base,
                                                               bool shift, bool control) noexcept;

}  // namespace vecto::ui::windows
