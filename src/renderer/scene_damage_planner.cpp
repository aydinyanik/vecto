#include "scene_damage_planner.hpp"
#include "skia_seamless_artboard.hpp"

#include <algorithm>

namespace vecto::renderer {
namespace {

// Along Curve can paint far beyond the source geometry at large Stroke widths,
// outside the item's visual bounds.
bool scene_has_path_gradient(const core::EvaluatedScene& scene) {
  const auto entries_have_gradient = [](const auto& entries) {
    return std::ranges::any_of(entries, [](const auto& entry) {
      return entry.path_length_material &&
          entry.path_length_material->mode == core::PathGradientMode::along_curve;
    });
  };
  return std::ranges::any_of(scene.items, [&](const auto& item) {
    if (entries_have_gradient(item.appearance_program)) return true;
    return std::ranges::any_of(item.style_program, [&](const auto& style) {
      return entries_have_gradient(style.entries);
    });
  });
}

// An item without visual bounds has unknown extents; its change cannot be bounded.
bool dirty_item_unbounded(const core::EvaluatedScene& scene) {
  return std::ranges::any_of(scene.dirty_item_indices, [&](std::size_t index) {
    return index < scene.items.size() && scene.items[index].visual_bounds.empty();
  });
}

// SDF materials can read geometry outside the painted item's own damage.
bool scene_has_sdf_material(const core::EvaluatedScene& scene) {
  const auto entries_have_sdf = [](const auto& entries) {
    return std::ranges::any_of(entries, [](const auto& entry) {
      return entry.material.type == core::FillMaterialType::sdf_gradient ||
          entry.material.type == core::FillMaterialType::curvature ||
          entry.material.type == core::FillMaterialType::thickness;
    });
  };
  return std::ranges::any_of(scene.items, [&](const auto& item) {
    if (entries_have_sdf(item.appearance_program) ||
        entries_have_sdf(item.appearance_layers)) return true;
    return std::ranges::any_of(item.style_program, [&](const auto& style) {
      return entries_have_sdf(style.entries);
    });
  });
}

}  // namespace

RetainedOverlayState retained_overlay_state(const CanvasOverlay* overlay) {
  if (!overlay) return {};
  return {true, overlay->preview.get(), overlay->pixel_preview.get(), overlay->transparency_background,
          overlay->background_palette, overlay->light_workspace_background,
          !overlay->pencil_cleanup_preview.empty(), overlay->pencil_cleanup_originals,
          overlay->show_tile_repeats};
}

void SceneDamagePlanner::reset(std::size_t buffer_count) {
  buffers_.assign(buffer_count, Buffer{});
  generation_.reset(); identity_.reset();
}

void SceneDamagePlanner::invalidate() noexcept {
  for (auto& buffer : buffers_) buffer = Buffer{};
  generation_.reset(); identity_.reset();
}

void SceneDamagePlanner::damage(core::Rect region) {
  for (auto& buffer:buffers_) if (buffer.valid)
    buffer.pending=buffer.pending ? core::united(*buffer.pending,region) : region;
}

bool scene_damage_continues(const core::EvaluatedScene& scene, std::optional<std::uint64_t> previous) {
  return previous && scene.generation == *previous + 1 && !scene.full_redraw &&
      scene.dirty_region && !dirty_item_unbounded(scene) &&
      !scene_has_sdf_material(scene) && !scene_has_path_gradient(scene) &&
      !detail::scene_has_seamless_board(scene);
}

bool scene_picture_unchanged(const core::EvaluatedScene& scene, std::optional<std::uint64_t> previous) {
  return previous && scene.generation == *previous + 1 && !scene.full_redraw &&
      scene.dirty_region && scene.dirty_region->empty() && scene.dirty_item_indices.empty();
}

SceneDamage SceneDamagePlanner::plan(std::size_t buffer, const core::EvaluatedScene& scene,
                                     const CanvasOverlay* overlay, const DamageView& view,
                                     bool reset) const {
  SceneDamage result;
  const bool same_scene = shows(scene);
  const bool follows = scene_picture_unchanged(scene, generation_) || scene_damage_continues(scene, generation_);
  if (buffer >= buffers_.size() || reset || (!same_scene && !follows)) {
    result.resets_peers = true;
    return result;
  }
  const auto& state = buffers_[buffer];
  if (!state.valid || state.overlay != retained_overlay_state(overlay)) return result;
  auto damage = state.pending;
  if (!same_scene)
    damage = damage ? core::united(*damage, *scene.dirty_region) : scene.dirty_region;
  result.full_redraw = false;
  if (!damage || damage->empty()) {
    result.skip = true;
    return result;
  }
  // A seamless board draws wrapped copies of an item away from the item itself, so a
  // damage region cannot name the items that paint inside it.
  if (detail::scene_has_seamless_board(scene)) {
    result.full_redraw = true;
    return result;
  }
  const auto region = antialias_safe_damage(scene, *damage, view.camera, view.logical_width,
                                            view.logical_height, view.device_scale);
  result.region = region;
  result.items = items_intersecting_damage(scene, region);
  return result;
}

void SceneDamagePlanner::drawn(std::size_t buffer, const core::EvaluatedScene& scene,
                               const CanvasOverlay* overlay, const SceneDamage& damage) {
  if (buffer >= buffers_.size()) return;
  const bool same_scene = shows(scene);
  for (std::size_t peer = 0; peer < buffers_.size(); ++peer) {
    if (peer == buffer) continue;
    auto& state = buffers_[peer];
    if (damage.resets_peers) state = Buffer{};
    else if (!same_scene && state.valid)
      state.pending = state.pending ? core::united(*state.pending, *scene.dirty_region)
                                    : scene.dirty_region;
  }
  auto& state = buffers_[buffer];
  state.valid = true;
  state.pending.reset();
  state.overlay = retained_overlay_state(overlay);
  generation_ = scene.generation; identity_ = scene.paint_identity;
}

}  // namespace vecto::renderer
