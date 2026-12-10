#include "product_canvas.hpp"
#include "spectral_refraction_handles.hpp"
#include "spectral_light_selection.hpp"
#include "../desktop/spectral_refraction_quick_bar.hpp"
#include "vecto/core/effect_animation.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/tool_commands.hpp"
#include <algorithm>
#include <cmath>
#include <numbers>

namespace vecto::ui::windows {
void ProductCanvas::sync_spectral_refraction_ui() {
  if (!spectral_quick_bar_) {
    const auto selected = editor_.session.selected_effect();
    const auto* effects = selected ? editor_.session.displayed_document().effects.effect_entries(selected->definition, selected->effect) : nullptr;
    if (!effects || std::ranges::none_of(*effects, [&](const auto& effect) {
      return effect.id == selected->effect && effect.type == core::EffectType::spectral_refraction;
    })) return;
    spectral_quick_bar_ = new vecto_desktop::SpectralRefractionQuickBar(editor_,
        [this] { submit_scene_and_overlays(); changed_(); },
        [this] { submit_scene_and_overlays(); notify_value_preview(); }, failed_, this,
        [this](core::EffectType type) { return spectral_effect_targets ? spectral_effect_targets(type) : std::vector<core::EffectSelection>{}; });
  }
  spectral_quick_bar_->sync();
  if (!spectral_quick_bar_->isHidden()) {
    const int y = mode_switch_ && !mode_switch_->isHidden() ? mode_switch_->geometry().bottom() + 8 : 12;
    spectral_quick_bar_->setGeometry(12, y, std::min(std::max(0, width()-24), spectral_quick_bar_->sizeHint().width()), spectral_quick_bar_->height());
    spectral_quick_bar_->raise();
  }
}
void ProductCanvas::capture_spectral_light(const core::EffectEntry& effect) {
  spectral_drag_light_.reset();
  if (effect.type == core::EffectType::spectral_refraction)
    if (const auto index = spectral_light_index(*this, editor_, effect)) spectral_drag_light_ = effect.spectral_refraction.lights[*index].id;
}
std::vector<core::AnimationPropertyAddress> ProductCanvas::spectral_handle_addresses(TransformHandle handle) const {
  std::vector<core::AnimationPropertyAddress> result;
  const auto layout = effect_handle_layout();
  if (!layout.count || layout.effect.type != core::EffectType::spectral_refraction) return result;
  if (const auto index = spectral_light_index(*this, editor_, layout.effect))
    for (const auto& name : spectral_handle_properties(layout.effect.spectral_refraction.lights[*index].id, handle))
      result.push_back({layout.selection.definition, core::effect_animation_property(layout.selection.effect, name)});
  return result;
}
core::EffectProperties ProductCanvas::spectral_handle_reset_properties(TransformHandle handle) const {
  core::EffectProperties result;
  const auto layout = effect_handle_layout();
  if (!layout.count || layout.effect.type != core::EffectType::spectral_refraction) return result;
  if (const auto index = spectral_light_index(*this, editor_, layout.effect))
    result.spectral_refraction.emplace().light = spectral_handle_reset(layout.selection.effect,
        layout.effect.spectral_refraction.lights[*index].id, handle);
  return result;
}
bool ProductCanvas::spectral_handle_sample(core::EffectProperties& properties, core::Point local) {
  if (!spectral_drag_light_ || !handle_start_effect_ || !handle_start_effect_selection_ || !active_handle_) return false;
  if (!spectral_effect_editable(editor_, *handle_start_effect_selection_)) return false;
  const auto& lights = handle_start_effect_->spectral_refraction.lights;
  const auto start = std::ranges::find(lights, *spectral_drag_light_, &core::SpectralLight::id);
  const auto* effects = editor_.session.displayed_document().effects.effect_entries(handle_start_effect_selection_->definition, handle_start_effect_selection_->effect);
  if (start == lights.end() || !effects) return false;
  const auto effect = std::ranges::find(*effects, handle_start_effect_selection_->effect, &core::EffectEntry::id);
  if (effect == effects->end()) return false;
  const auto& current_lights = effect->spectral_refraction.lights;
  const auto current = std::ranges::find(current_lights, *spectral_drag_light_, &core::SpectralLight::id);
  if (current == current_lights.end()) return false;
  const double angle = std::atan2(local.y-start->y, local.x-start->x);
  effect_handle_angle_delta_ += std::remainder(angle-effect_handle_pointer_angle_, 2*std::numbers::pi);
  effect_handle_pointer_angle_ = angle;
  const double snapped = core::snapped_rotation_delta_degrees(effect_handle_angle_delta_*180/std::numbers::pi,
      snap_preferences_, handle_modifiers_.testFlag(Qt::ControlModifier), handle_modifiers_.testFlag(Qt::ShiftModifier));
  auto patch = spectral_handle_patch(effect->id, *start, *current, *active_handle_,
      {local.x-handle_start_pointer_local_.x, local.y-handle_start_pointer_local_.y}, snapped);
  if (!patch.x && !patch.y && !patch.direction && !patch.width) return false;
  properties.spectral_refraction.emplace().light = std::move(patch); return true;
}
void ProductCanvas::spectral_handle_overlay(renderer::CanvasOverlay& overlay) const {
  // The existing arbitrary-symbol effect overlay accepts the active component's three handles.
  overlay.effect_is_transition = true;
  overlay.effect_symbols[0] = renderer::ParameterHandleSymbol::light;
  overlay.effect_symbols[1] = renderer::ParameterHandleSymbol::rotation;
  overlay.effect_symbols[2] = renderer::ParameterHandleSymbol::width;
  overlay.effect_hovered_handle = hovered_handle_ == TransformHandle::spectral_position ? 1 :
      hovered_handle_ == TransformHandle::spectral_direction ? 2 : hovered_handle_ == TransformHandle::spectral_width ? 3 : 0;
}
}
