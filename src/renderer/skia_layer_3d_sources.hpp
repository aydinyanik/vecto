#pragma once
#include "skia_layer_3d_export.hpp"
#include "vecto/core/evaluator.hpp"
#include "vecto/core/layer_3d_scene.hpp"
#include <span>
#include "include/core/SkRefCnt.h"
#include <array>
#include <unordered_map>
#include "solid/render/render_budget.hpp"
class SkImage;
namespace vecto::solid {struct CanvasTexture;}

namespace vecto::renderer {
struct Layer3DSourceIndex final {
  core::EvaluatedScene scene, raster_scene;
  std::shared_ptr<solid::RenderBudget> budget;
  std::vector<std::vector<std::size_t>> item_scopes;
  std::unordered_map<core::Layer3DKey,std::vector<std::size_t>,core::Layer3DKeyHash> enclosing;
};
[[nodiscard]] std::shared_ptr<const Layer3DSourceIndex> index_layer_3d_sources(const core::EvaluatedScene&, std::shared_ptr<solid::RenderBudget> = {});
// Frozen source paint with layer and enclosing post-appearance removed. Local
// masks, filters and internal isolation stay at their original composition stage.
struct Layer3DSourceSet final {
  core::Layer3DKey key;
  std::shared_ptr<const Layer3DSourceIndex> index;
  std::uint64_t artwork_revision{}, program_revision{};
  std::vector<std::size_t> enclosing_scopes{};
};
[[nodiscard]] Layer3DSourceSet prepare_layer_3d_sources(
    const core::EvaluatedScene&, const core::Layer3DScope&);
[[nodiscard]] Layer3DSourceSet prepare_layer_3d_sources(
    std::shared_ptr<const Layer3DSourceIndex>, const core::Layer3DScope&);
[[nodiscard]] core::EvaluatedScene layer_3d_source_scene(const Layer3DSourceSet&,
    std::span<const std::size_t> items, bool spatial_card);

}
