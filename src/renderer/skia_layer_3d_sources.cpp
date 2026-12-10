#include "skia_layer_3d_sources.hpp"
#include "solid/render/solid_frame_gather.hpp"
#include "solid/render/external_artwork.hpp"
#include "linux/solid_vulkan_interop.hpp"
#include "include/core/SkCanvas.h"
#include "include/core/SkImage.h"
#include "include/core/SkPaint.h"
#include "include/core/SkShader.h"
#include "vecto/core/spatial_scene.hpp"
#include "vecto/core/gltf_frame.hpp"
#include <algorithm>
#include <stdexcept>

namespace vecto::renderer {
std::shared_ptr<const Layer3DSourceIndex> index_layer_3d_sources(const core::EvaluatedScene& scene,std::shared_ptr<solid::RenderBudget> budget) {
  if (!scene.layers_3d) throw std::runtime_error("3D Layer sources require a publication");
  auto result=std::make_shared<Layer3DSourceIndex>();result->scene=scene;
  result->budget=budget ? std::move(budget) : std::make_shared<solid::RenderBudget>();
  result->raster_scene=scene;result->raster_scene.paint_scopes.clear();
  result->raster_scene.layers_3d.reset();result->raster_scene.spatial_runs.clear();
  result->raster_scene.items=std::vector<core::DrawItem>{};
  // Source rasters carry paint/context only. Do not copy whole-publication/editor
  // indexes again for each selected item or card.
  result->raster_scene.occurrences.clear();result->raster_scene.manipulation_proxies.clear();
  result->raster_scene.point_sources.clear();result->raster_scene.slice_cutter_paths.clear();
  result->raster_scene.rig_mesh_plans.clear();
  result->raster_scene.perspective_planes.clear();result->raster_scene.stale_perspective_grids.clear();
  result->raster_scene.onion_ghosts.clear();result->raster_scene.dirty_item_indices.clear();
  for (auto& board:result->raster_scene.artboards) board.color={0,0,0,0};
  result->raster_scene.artboard_color={0,0,0,0};
  result->item_scopes.resize(scene.items.size());
  for (std::size_t p=0;p<scene.paint_scopes.size();++p) {
    const auto& scope=scene.paint_scopes[p];
    for (auto item=scope.begin;item<scope.end;++item) result->item_scopes.at(item).push_back(p);
  }
  std::vector<std::size_t> enclosing;
  using Op=core::Layer3DPaintOperation;
  const auto visit=[&](auto&& self,const std::vector<core::Layer3DPaintCommand>& program)->void {
    for (const auto& command:program) {
      if (command.operation==Op::enter_scope) enclosing.push_back(command.index);
      else if (command.operation==Op::leave_scope) enclosing.pop_back();
      else if (command.operation==Op::draw_layer) {
        const auto& child=scene.layers_3d->layers.at(command.index);
        result->enclosing.emplace(child.key,enclosing);self(self,child.body_program);
      }
    }
  };
  visit(visit,scene.layers_3d->outer_program);
  return result;
}
Layer3DSourceSet prepare_layer_3d_sources(std::shared_ptr<const Layer3DSourceIndex> index,
    const core::Layer3DScope& layer) {
  if (!index || layer.boundary_scope>=index->scene.paint_scopes.size())
    throw std::runtime_error("3D Layer sources require a published boundary");
  const auto found=index->enclosing.find(layer.key);
  if (found==index->enclosing.end()) throw std::runtime_error("3D Layer source boundary is missing from its paint program");
  return {layer.key,std::move(index),layer.revisions.artwork,layer.revisions.composition,found->second};
}
Layer3DSourceSet prepare_layer_3d_sources(const core::EvaluatedScene& scene,const core::Layer3DScope& layer) {
  return prepare_layer_3d_sources(index_layer_3d_sources(scene),layer);
}
core::EvaluatedScene layer_3d_source_scene(const Layer3DSourceSet& sources,
    std::span<const std::size_t> items, bool spatial_card) {
  auto selected=std::vector<std::size_t>(items.begin(),items.end());
  std::ranges::sort(selected);selected.erase(std::unique(selected.begin(),selected.end()),selected.end());
  std::vector<core::DrawItem> copies;copies.reserve(selected.size());
  for (const auto index:selected) {
    if (index>=sources.index->scene.items.size()) throw std::runtime_error("3D source item is outside its snapshot");
    auto item=sources.index->scene.items[index];
    std::erase_if(item.composite_scopes,[&](const auto& composite) {
      return std::ranges::any_of(sources.enclosing_scopes,[&](auto scope) {
        const auto& paint=sources.index->scene.paint_scopes[scope];
        return paint.owner==composite.object && paint.occurrence==composite.occurrence;
      });
    });
    copies.push_back(std::move(item));
  }
  auto result=sources.index->raster_scene;result.items=std::move(copies);
  // A source raster contains only the indexed source subset. Layer substitution
  // and its nested publication are never recursively evaluated inside it.
  result.layers_3d.reset();result.spatial_runs.clear();
  std::vector<std::size_t> relevant;
  for (const auto item:selected) {
    const auto& scopes=sources.index->item_scopes.at(item);
    relevant.insert(relevant.end(),scopes.begin(),scopes.end());
  }
  std::ranges::sort(relevant);relevant.erase(std::unique(relevant.begin(),relevant.end()),relevant.end());
  for (const auto index:relevant) {
    if (std::ranges::find(sources.enclosing_scopes,index)!=sources.enclosing_scopes.end()) continue;
    const auto& paint=sources.index->scene.paint_scopes[index];
    const auto begin=std::ranges::lower_bound(selected,paint.begin);
    const auto end=std::ranges::lower_bound(selected,paint.end);
    if (begin==end) continue;
    auto scope=paint;scope.begin=std::size_t(begin-selected.begin());scope.end=std::size_t(end-selected.begin());
    result.paint_scopes.push_back(std::move(scope));
  }
  result.dirty_item_indices.clear();result.dirty_region.reset();result.full_redraw=true;
  result.paint_identity=std::make_shared<const std::uint8_t>(0);
  if (spatial_card) {
    // Object blending needs the actual camera prefix; source pixels contain only
    // local paint. Opacity is carried separately by the primary participant.
    for (auto& scope:result.paint_scopes) if (scope.depth_ordered_card) {
      scope.opacity=1;scope.blend_mode=core::BlendMode::normal;
      for (auto& item:result.items)
        for (auto& composite:item.composite_scopes) if (composite.object==scope.owner && composite.occurrence==scope.occurrence) {
          composite.opacity=1;composite.blend_mode=core::BlendMode::normal;
        }
    }
    core::restore_spatial_sources(result);
  }
  return result;
}
}
