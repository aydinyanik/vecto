#include "paint_field_brush.hpp"
#include "paint_color_sets.hpp"

namespace vecto::ui::windows {

PaintFieldBrush& paint_field_brush() {
  static PaintFieldBrush brush;
  return brush;
}

std::function<void()>& paint_field_brush_changed() {
  static std::function<void()> callback;
  return callback;
}

namespace {
struct EraserSlot {
  double radius{24.0}, hardness{0.5};  // the inactive end's values
  bool active{};
};
EraserSlot& eraser_slot() {
  static EraserSlot slot;
  return slot;
}
// Each Paint Layer mode (Paint, Smudge, Erase, ...) keeps its own size and
// strength: switching modes stores the
// outgoing mode's values and restores the incoming mode's, once it has some.
struct ModeSlot {
  double radius{}, strength{};
  bool set{};
};
std::array<ModeSlot, kPaintLayerModeLabels.size()>& mode_slots() {
  static std::array<ModeSlot, kPaintLayerModeLabels.size()> remembered;
  return remembered;
}
// Smudge and Liquify keep their own hardness and start soft, as a hard edge shows
// wherever paint moves; the other modes share theirs.
struct SoftModeHardness {
  double smudge{0.0}, liquify{0.25}, others{0.5};
};
SoftModeHardness& soft_mode_hardness() {
  static SoftModeHardness hardness;
  return hardness;
}
double& mode_hardness(core::PaintStrokeMode mode) {
  auto& hardness = soft_mode_hardness();
  if (mode == core::PaintStrokeMode::smudge) return hardness.smudge;
  if (mode == core::PaintStrokeMode::liquify) return hardness.liquify;
  return hardness.others;
}
}  // namespace

void set_paint_field_brush(PaintFieldBrush brush) {
  brush.radius = std::clamp(brush.radius, 0.5, 10'000.0);
  brush.hardness = std::clamp(brush.hardness, 0.0, 1.0);
  brush.strength = std::clamp(brush.strength, 0.0, 1.0);
  brush.flow = std::clamp(brush.flow, 0.01, 1.0);
  brush.detail = std::clamp(brush.detail, 0.01, 1000.0);
  brush.blur_size = std::clamp(brush.blur_size, 0.1, 1000.0);
  brush.clone_overlay = std::clamp(brush.clone_overlay, 0.0, 1.0);
  const auto& current = paint_field_brush();
  if (brush.color != current.color && brush.swatch == current.swatch) brush.swatch = {};
  if (brush.layer_mode != current.layer_mode && !eraser_slot().active) {
    auto& remembered = mode_slots();
    remembered[std::size_t(current.layer_mode)] = {current.radius, current.strength, true};
    // A caller that also changes the size or strength keeps its own values.
    if (const auto& next = remembered[std::size_t(brush.layer_mode)]; next.set) {
      if (brush.radius == current.radius) brush.radius = next.radius;
      if (brush.strength == current.strength) brush.strength = next.strength;
    }
    auto& leaving_hardness = mode_hardness(current.layer_mode);
    auto& entering_hardness = mode_hardness(brush.layer_mode);
    if (&leaving_hardness != &entering_hardness) {
      leaving_hardness = current.hardness;
      if (brush.hardness == current.hardness) brush.hardness = entering_hardness;
    }
  }
  if (brush == paint_field_brush()) return;
  const bool ink_changed = brush.color != current.color || brush.swatch != current.swatch;
  paint_field_brush() = brush;
  // A new ink color selects a Color Set color or becomes the loose color.
  if (ink_changed) sync_paint_color_sets(brush);
  if (paint_field_brush_changed()) paint_field_brush_changed()();
}

bool paint_field_eraser_end() { return eraser_slot().active; }

void set_paint_field_eraser_end(bool eraser) {
  auto& slot = eraser_slot();
  if (slot.active == eraser) return;
  auto brush = paint_field_brush();
  std::swap(brush.radius, slot.radius);
  std::swap(brush.hardness, slot.hardness);
  slot.active = eraser;
  set_paint_field_brush(brush);
}

core::PaintFieldBrushMode paint_field_base_mode() {
  return eraser_slot().active ? core::PaintFieldBrushMode::erase : paint_field_brush().mode;
}

core::PaintStrokeMode paint_layer_base_mode() {
  return eraser_slot().active ? core::PaintStrokeMode::erase : paint_field_brush().layer_mode;
}

core::PaintStrokeMode paint_layer_mode_for_modifiers(core::PaintStrokeMode base, bool shift, bool control) noexcept {
  using Mode = core::PaintStrokeMode;
  if (base == Mode::liquify || base == Mode::heal) return base;
  // Shift alone draws straight lines in the current mode.
  if (shift) return control ? Mode::blur : base;
  if (!control) return base;
  switch (base) {
    case Mode::paint: return Mode::erase;
    case Mode::erase: return Mode::paint;
    case Mode::blur: return Mode::sharpen;
    case Mode::sharpen: return Mode::blur;
    case Mode::dodge: return Mode::burn;
    case Mode::burn: return Mode::dodge;
    case Mode::smudge: return Mode::smudge;
    case Mode::clone: return Mode::clone;
    case Mode::liquify: return Mode::liquify;
    case Mode::heal: return Mode::heal;
  }
  return base;
}

core::PaintLiquifyTool paint_liquify_tool_for_control(core::PaintLiquifyTool tool, bool control) noexcept {
  using Tool = core::PaintLiquifyTool;
  if (!control) return tool;
  switch (tool) {
    case Tool::forward_warp: return Tool::reconstruct;
    case Tool::reconstruct: return Tool::forward_warp;
    case Tool::pucker: return Tool::bloat;
    case Tool::bloat: return Tool::pucker;
    case Tool::twirl:
    case Tool::push_left: return tool;
  }
  return tool;
}

std::size_t& paint_field_overlay_color() {
  static std::size_t index{};
  return index;
}

double& rig_weight_overlay_opacity() {
  static double opacity{kRigWeightOverlayDefaultOpacity};
  return opacity;
}

bool& rig_weight_mirror_enabled() {
  static bool enabled{};
  return enabled;
}

core::PaintFieldBrushMode paint_field_mode_for_modifiers(core::PaintFieldBrushMode base,
                                                               bool shift, bool control) noexcept {
  using Mode = core::PaintFieldBrushMode;
  // Shift alone draws straight lines in the current mode.
  if (shift) return control ? Mode::blur : base;
  if (!control) return base;
  return base == Mode::paint ? Mode::erase : base == Mode::erase ? Mode::paint
      : base == Mode::inflate ? Mode::pinch : base;
}

}  // namespace vecto::ui::windows
