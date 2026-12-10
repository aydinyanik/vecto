#include "skia_spectral_scope.hpp"
#include "skia_spectral_boundary.hpp"
#include "skia_render_caches.hpp"
#include "skia_scene_draw_internal.hpp"
#include "vecto/core/evaluator.hpp"
#include "include/core/SkMatrix.h"
#include "include/core/SkPath.h"
#include "include/pathops/SkPathOps.h"

#include <algorithm>
#include <cstdint>
#include <deque>
#include <vector>

namespace vecto::renderer {
namespace {
bool unchanged_coverage(const core::EvaluatedPaintScope& scope) {
  return scope.opacity == 1 &&
      (scope.blend_mode == core::BlendMode::normal || scope.blend_mode == core::BlendMode::pass_through) &&
      !scope.clip && !scope.shape_clip && !scope.pattern && !scope.particle_clip_projection && !scope.depth_ordered_card;
}
bool first_optical_stage(const core::EvaluatedPaintScope& scope) {
  bool found = false;
  for (const auto& style : scope.filters) {
    if (!style.entries.empty()) return false;
    for (const auto& effect : style.effects) {
      if (!detail::effect_is_active(effect)) continue;
      // Group/mask composition must retain its actual raster stage input.
      if (found || effect.type != core::EffectType::spectral_refraction) return false;
      found = true;
    }
  }
  return found;
}
struct InputKey final {
  std::uint32_t path{};
  core::AffineTransform world;
  friend bool operator==(const InputKey&, const InputKey&) = default;
};
struct ScopeCache final {
  struct Entry final {
    std::vector<InputKey> inputs;
    std::shared_ptr<const SkPath> path;
    std::size_t bytes() const { return inputs.capacity()*sizeof(InputKey) + path->approximateBytesUsed(); }
  };
  std::deque<Entry> entries;
  static constexpr std::size_t budget = 16*1024*1024;

  std::shared_ptr<const SkPath> get(std::vector<InputKey> keys,
      const std::vector<std::shared_ptr<const SkPath>>& paths) {
    const auto found = std::find_if(entries.begin(), entries.end(), [&](const auto& entry) { return entry.inputs == keys; });
    if (found != entries.end()) {
      auto entry = std::move(*found); entries.erase(found); entries.push_front(std::move(entry));
      return entries.front().path;
    }
    SkPath result;
    for (std::size_t i = 0; i < paths.size(); ++i) {
      const auto& m = keys[i].world;
      const auto matrix = SkMatrix::MakeAll(float(m.a),float(m.c),float(m.tx),
          float(m.b),float(m.d),float(m.ty),0,0,1);
      auto next = paths[i]->makeTransform(matrix);
      if (result.isEmpty()) result = std::move(next);
      else {
        SkPath combined;
        if (!Op(result,next,kUnion_SkPathOp,&combined)) return {};
        result = std::move(combined);
      }
    }
    auto path = std::make_shared<const SkPath>(std::move(result));
    Entry entry{std::move(keys),path};
    auto bytes = entry.bytes();
    if (bytes <= budget) {
      for (const auto& cached : entries) bytes += cached.bytes();
      while (!entries.empty() && (entries.size() >= 16 || bytes > budget)) {
        bytes -= entries.back().bytes(); entries.pop_back();
      }
      entries.push_front(std::move(entry));
    }
    return path;
  }
};
}

std::shared_ptr<const SkPath> spectral_scope_boundary(const core::EvaluatedScene& scene, std::size_t index) {
  const auto& scope = scene.paint_scopes.at(index);
  if (!first_optical_stage(scope) || !unchanged_coverage(scope) || scope.begin >= scope.end) return {};
  for (std::size_t i = index + 1; i < scene.paint_scopes.size(); ++i) {
    const auto& child = scene.paint_scopes[i];
    if (child.begin >= scope.end) break;
    if (child.begin < scope.begin || child.end > scope.end) continue;
    if (!unchanged_coverage(child)) return {};
    for (const auto& style : child.filters)
      if (!style.entries.empty() || std::ranges::any_of(style.effects, detail::effect_is_active)) return {};
  }
  std::vector<InputKey> keys;
  std::vector<std::shared_ptr<const SkPath>> paths;
  for (std::size_t i = scope.begin; i < scope.end; ++i) {
    const auto& item = scene.items[i];
    if (!item.paint_visible) continue;
    if (!item.composite_scopes.empty() || item.particle_paint || item.particle_batch ||
        item.perspective_source_to_world || item.continuous_blend_owner || item.text_layout) return {};
    auto path = spectral_input_boundary(item);
    if (!path) return {};
    keys.push_back({path->getGenerationID(),item.world_matrix});
    paths.push_back(std::move(path));
  }
  if (paths.empty()) return {};
  return detail::render_caches().get<ScopeCache>().get(std::move(keys),paths);
}
}
