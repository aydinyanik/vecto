#include "vecto/platform/environment.hpp"
#include "solid_frame_gather.hpp"
#include "vecto/core/gltf_spatial.hpp"
#include "vecto/core/camera_lens.hpp"
#include "vecto/core/catcher_outline.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/evaluator.hpp"
#include "vecto/core/particle_output.hpp"
#include "vecto/core/spatial_scene.hpp"
#include "vecto/core/spatial_viewport.hpp"
#include "vecto/core/solid_scene.hpp"
#include "vecto/core/plane_family.hpp"
#include "vecto/core/layer_3d_family.hpp"
#include "vecto/core/plane_intent.hpp"
#include <string>
#include <cstdlib>
#include <cstdio>
#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <unordered_map>
#include <unordered_set>

namespace vecto::solid {
using core::flat_to_spatial;
using core::item_solid;
namespace {
// Depth (artboard px) between the farthest traced object and the camera receiver proxy.
constexpr double kCameraReceiverBehind=1;
core::Rect unite(core::Rect a, core::Rect b) noexcept {
  if (a.width<=0 || a.height<=0) return b;
  if (b.width<=0 || b.height<=0) return a;
  const double left=std::min(a.x,b.x),top=std::min(a.y,b.y);
  return {left,top,std::max(a.x+a.width,b.x+b.width)-left,std::max(a.y+a.height,b.y+b.height)-top};
}
core::SpatialMatrix translation(double x, double y) noexcept {
  core::SpatialMatrix result; result.m[3]=x; result.m[7]=y;
  return result;
}
// Clone Info rows (Material::program_clone) of a Cloner member's item; empty outside Cloners.
std::optional<std::array<float, 24>> clone_values(const core::DrawItem& item) {
  if (!item.clone_shading) return std::nullopt;
  const auto& clone = *item.clone_shading;
  // Material graphs compute in linear Rec.709, like their Color constants.
  const auto linear = core::color_in_space(clone.color, core::ColorSpace::linear_srgb);
  const float normalized = clone.count > 1 ? float(clone.member) / float(clone.count - 1) : 0.f;
  return std::array<float, 24>{
      float(linear.red), float(linear.green), float(linear.blue), float(clone.opacity),
      float(clone.hue), float(clone.saturation), float(clone.lightness), float(clone.value),
      float(clone.index), float(clone.count), normalized, float(clone.random),
      float(clone.position[0]), float(clone.position[1]), float(clone.position[2]), 0.f,
      float(clone.rotation[0]), float(clone.rotation[1]), float(clone.rotation[2]), 0.f,
      float(clone.scale[0]), float(clone.scale[1]), float(clone.scale[2]), 0.f};
}
core::SpatialBox local_object_bounds(const SolidFrameObject& object, core::Rect footprint) {
  if (object.parametric_3d) {
    const auto half = core::parametric_3d_half_extents(*object.parametric_3d);
    return {{-half[0], -half[1], -half[2]}, {half[0], half[1], half[2]}};
  }
  const auto [front, back] = object.gltf
      ? core::SolidDepthRange{object.gltf_bounds.minimum[2], object.gltf_bounds.maximum[2]}
      : core::solid_depth_range(object.solid);
  return {{footprint.x, footprint.y, front},
          {footprint.x + footprint.width, footprint.y + footprint.height, back}};
}
}
bool document_has_solids(const core::Document& document) noexcept {
  return !document.solids.solids().empty();
}
bool document_traces(const core::Document& document) noexcept {
  return !document.layers_3d.all().empty() || document_has_solids(document) || !document.planes.planes().empty();
}
namespace {
using ScopeLookup = std::unordered_map<std::size_t, const core::EvaluatedPaintScope*>;
ScopeLookup prepare_scopes(const core::EvaluatedScene& scene) {
  ScopeLookup result;
  for (const auto& scope : scene.paint_scopes)
    if (scope.depth_ordered_card) result.try_emplace(scope.begin, &scope);
  return result;
}
SolidGather gather_prepared_layer(const core::EvaluatedScene& scene, const core::Document& document,
    const core::Layer3DScope& layer, core::SolidSourceCache& sources, const ScopeLookup& scopes) {
  SolidGather gather;
  gather.artboard=layer.key.artboard;
  gather.layer=layer.key;
  gather.participants=layer.participants;
  gather.blend_space=scene.blend_mode_space.value_or(core::BlendModeSpace::perceptual);
  gather.rendering_space=document.color.rendering_space();
  gather.settings=solid_render_settings(layer.settings);
  gather.environment.kind=layer.settings.environment;
  if (layer.settings.environment==core::EnvironmentSource::image && layer.settings.environment_image)
    if (const auto* image=document.raster.find_image(*layer.settings.environment_image)) {
      gather.environment.image=image->original;
      gather.environment.image_name=image->name;
    }
  gather.environment_gain=float(std::exp2(layer.settings.environment_exposure));
  gather.environment_rotation=float(layer.settings.environment_rotation*3.14159265358979323846/180);
  for (std::size_t p=0;p<layer.participants.size();++p) {
    const auto& participant=layer.participants[p];
    const auto& owner=participant.id.intent_owner;
    PrimaryParticipant primary{participant.id};
    primary.region=participant.primary_region ? std::uint32_t(*participant.primary_region) : ~0u;
    primary.paint_tie=std::uint32_t(p);
    if (!participant.items.empty())
      if (const auto found=scopes.find(participant.items.front()); found!=scopes.end()) {
        primary.opacity=float(found->second->opacity);primary.blend=found->second->blend_mode;
      }
    gather.primary_participants.push_back(primary);
    for (const auto index:participant.items)
      if (index>=scene.items.size()) throw std::runtime_error("3D Layer participant item is outside its snapshot");
    switch (participant.id.kind) {
      case core::Layer3DParticipantKind::gltf_mesh: {
        std::uint32_t fragment{};
        for(const auto index:participant.items) {
          const auto& item=scene.items[index];
          const auto frame=item.image_pixels ? std::dynamic_pointer_cast<const core::GltfFrame>(item.image_pixels->external) : nullptr;
          if(!frame || !frame->pose) {
            // Name why: an evaluation that failed leaves its message in the pixels' status.
            std::string reason="3D Layer glTF source pose is missing";
            if(!item.image_pixels) reason+=" (the model was not evaluated)";
            else if(!item.image_pixels->status.empty()) reason+=": "+item.image_pixels->status;
            else if(!frame) reason+=" (its pixels hold no glTF frame)";
            if(vecto::platform::environment_set("VECTO_PARTICLE_DRAW_TRACE"))
              std::fprintf(stderr,"gltf-gather owner=%s %s\n",owner.text().c_str(),reason.c_str());
            throw std::runtime_error(reason);
          }
          gather.solid_items.push_back(index);gather.solid_item_owners.push_back(owner);
          for(std::size_t node=0;node<frame->source->nodes.size();++node) {
            const auto& source_node=frame->source->nodes[node];
            if(!source_node.mesh || !core::gltf_scene_node(*frame,node) ||
                (node<frame->node_visibility.size() && !frame->node_visibility[node]))continue;
            const auto bounds=core::gltf_node_bounds(*frame->source,*frame->pose,node);
            for(std::size_t primitive=0;primitive<frame->source->meshes[*source_node.mesh].primitives.size();++primitive) {
              SolidFrameObject object;
              object.owner=owner;object.instance=fragment++;object.participant=std::uint32_t(p);
              object.gltf=frame;object.gltf_node=node;object.gltf_primitive=primitive;object.gltf_bounds=bounds;
              object.placement=core::compose(participant.artboard_from_local,core::gltf_node_placement(*frame,node));
              object.clone=clone_values(item);
              gather.objects.push_back(std::move(object));gather.object_items.push_back(index);
              gather.object_bounds.push_back({bounds.minimum[0],bounds.minimum[1],
                  bounds.maximum[0]-bounds.minimum[0],bounds.maximum[1]-bounds.minimum[1]});
              gather.object_participants.push_back(p);gather.owners.push_back(owner);
            }
          }
        }
        break;
      }
      case core::Layer3DParticipantKind::solid: {
        const auto* intent=document.solids.solid(owner);
        if (!intent) throw std::runtime_error("3D Layer solid intent is missing from its sampled document");
        std::uint32_t fragment{};
        for (const auto index:participant.items) {
          gather.solid_items.push_back(index);
          gather.solid_item_owners.push_back(owner);
          const auto fill=core::evaluated_solid_fill(scene.items[index],sources);
          if (!fill) continue;
          gather.objects.push_back({owner,fragment++,fill->path,participant.artboard_from_local,*intent,std::uint32_t(p)});
          gather.objects.back().parametric_3d = scene.items[index].parametric_3d;
          gather.objects.back().surface_material = scene.items[index].surface_material;
          gather.objects.back().clone = clone_values(scene.items[index]);
          gather.object_items.push_back(index);
          gather.object_bounds.push_back(fill->path->bounds);
          gather.object_participants.push_back(p);
          gather.owners.push_back(owner);
        }
        break;
      }
      case core::Layer3DParticipantKind::artwork: {
        GatheredCard card{owner,{},{},{}};
        for (const auto index:participant.items) {
          const auto& item=scene.items[index];
          if (item.particle_pose || core::spatial_particle_batch(item)) continue;
          if (!item.spatial_card) { gather.artwork_items.push_back(index); continue; }
          if (!item.spatial_card->source_visible) continue;
          const auto& source=*item.spatial_card;
          // Source rasters use flat workspace bounds, not path-local coordinates.
          // The published participant transform includes item.world_matrix; applying
          // it again to those bounds doubles the object's translation/rotation.
          if (card.items.empty()) {
            const auto local_from_world=core::inverse(item.world_matrix);
            if (!local_from_world) continue;
            card.placement=core::compose(participant.artboard_from_local,core::spatial_matrix(*local_from_world));
          }
          card.items.push_back(index);
          card.bounds=unite(card.bounds,source.source_visual_bounds.empty() ? source.source_bounds : source.source_visual_bounds);
        }
        if (!card.items.empty() && !card.bounds.empty()) {
          card.placement=core::compose(card.placement,translation(card.bounds.x,card.bounds.y));
          gather.cards.push_back(std::move(card));
          gather.card_participants.push_back(p);
        }
        break;
      }
      case core::Layer3DParticipantKind::catcher: {
        const auto* intent=document.planes.plane(owner);
        if (!intent) throw std::runtime_error("3D Layer catcher intent is missing from its sampled document");
        gather.catchers.push_back({owner,participant.artboard_from_local,*intent,std::uint32_t(p)});
        gather.catcher_participants.push_back(p);
        break;
      }
      case core::Layer3DParticipantKind::particle_objects: {
        // The traced objects composite with the opacity and blend of the system's own paint scope.
        for (const auto& scope:scene.paint_scopes)
          if (scope.owner==owner && !scope.filter_layer) {
            gather.primary_participants.back().opacity=float(scope.opacity);
            if (scope.blend_mode!=core::BlendMode::pass_through)
              gather.primary_participants.back().blend=scope.blend_mode;
            break;
          }
        gather.particle_systems.emplace_back(owner,std::uint32_t(p));
        break;
      }
      case core::Layer3DParticipantKind::area_light: {
        const auto* intent=document.area_lights.area_light(owner);
        if (!intent) throw std::runtime_error("3D Layer light intent is missing from its sampled document");
        gather.lights.push_back({owner,participant.artboard_from_local,*intent,std::uint32_t(p)});
        break;
      }
    }
  }
  std::sort(gather.owners.begin(),gather.owners.end(),[](const auto& a,const auto& b) { return a.text()<b.text(); });
  gather.owners.erase(std::unique(gather.owners.begin(),gather.owners.end()),gather.owners.end());
  std::sort(gather.artwork_items.begin(),gather.artwork_items.end());
  gather.program=std::make_shared<const PrimaryCompositionProgram>(compile_primary_composition(layer,gather));
  return gather;
}
}  // namespace
SolidGather gather_layer_3d(const core::EvaluatedScene& scene, const core::Document& document,
    const core::Layer3DScope& layer, core::SolidSourceCache* sources) {
  core::SolidSourceCache local_sources;
  return gather_prepared_layer(scene, document, layer, sources ? *sources : local_sources, prepare_scopes(scene));
}
SolidGatherCollection gather_layers_3d(const core::EvaluatedScene& scene, const core::Document& document,
    std::span<const core::Layer3DKey> keys, core::SolidSourceCache* sources) {
  SolidGatherCollection result;
  if (!scene.layers_3d) {
    if (!keys.empty()) throw std::invalid_argument("3D Layer publication is missing");
    return result;
  }
  std::unordered_map<core::Layer3DKey, const core::Layer3DScope*, core::Layer3DKeyHash> layers;
  for (const auto& layer : scene.layers_3d->layers)
    if (!layers.emplace(layer.key, &layer).second) throw std::invalid_argument("Duplicate 3D Layer key");
  const auto scopes = prepare_scopes(scene);
  core::SolidSourceCache local_sources;
  const auto gather = [&](const core::Layer3DKey& key) {
    const auto found = layers.find(key);
    if (found == layers.end()) throw std::invalid_argument("Requested 3D Layer is missing");
    if (result.contains(key)) throw std::invalid_argument("Duplicate requested 3D Layer");
    result.emplace(key, gather_prepared_layer(scene, document, *found->second, sources ? *sources : local_sources, scopes));
  };
  if (keys.empty()) for (const auto& layer : scene.layers_3d->layers) gather(layer.key);
  else for (const auto& key : keys) gather(key);
  return result;
}
SolidFrameInput gathered_input(const SolidGather& gather) {
  SolidFrameInput input;
  input.primary_program=gather.program;
  input.objects=gather.objects;
  input.catchers=gather.catchers;
  input.lights=gather.lights;
  input.settings=gather.settings;
  input.rendering_space=gather.rendering_space;
  input.environment_source=gather.environment;
  input.environment_gain=gather.environment_gain; input.environment_rotation=gather.environment_rotation;
  return input;
}
SolidRenderSettings solid_render_settings(const core::Layer3DIntent& settings) noexcept {
  const auto count=[](double value,double low) { return unsigned(std::max(low,std::round(value))); };
  const auto bounces=[](double value) {
    return std::uint8_t(std::clamp(std::round(value),0.0,double(core::kMaxBouncesPerType)));
  };
  SolidRenderSettings result;
  result.sample_ceiling=count(settings.samples,1);
  result.sampling={float(settings.adaptive_threshold),count(settings.adaptive_min_samples,1)};
  result.bounces={bounces(settings.diffuse_bounces),bounces(settings.reflection_bounces),
                  bounces(settings.refraction_bounces),bounces(settings.volume_bounces)};
  result.denoise=settings.denoise;
  // The authored range (layer_3d.dicing_rate, shader-graph.md SG-007): 0.5 to 64 pixels.
  result.dicing_rate=std::isfinite(settings.dicing_rate) ? float(std::clamp(settings.dicing_rate,0.5,64.0)) : 1.f;
  return result;
}
std::optional<core::SpatialMatrix> camera_receiver_plane_placement(const core::CameraView& view, double width,
    double height, const SolidGather& gather) {
  const auto to_world=core::inverse(view.world_to_view);
  const auto k=core::camera_intrinsics(view);
  if (!to_world || !(width>0) || !(height>0) || !(std::abs(k.fx)>0) || !(std::abs(k.fy)>0)) return std::nullopt;
  double depth=view.world_to_view.map({width/2,height/2,0}).z;
  // A backdrop behind every traced object, from any side: solids stand in front of the
  // artwork and catchers receive shadows for the artwork behind them.
  const auto behind=[&](core::SpatialPoint p) {
    const auto z=view.world_to_view.map(p).z;
    if (std::isfinite(z)) depth=std::max(depth,z+kCameraReceiverBehind);
  };
  for (std::size_t n=0;n<gather.objects.size();++n) {
    const auto& object=gather.objects[n];
    const auto local = local_object_bounds(object, gather.object_bounds[n]);
    for (unsigned corner=0;corner<8;++corner)
      behind(object.placement.map({corner & 1 ? local.maximum.x : local.minimum.x,
                                   corner & 2 ? local.maximum.y : local.minimum.y,
                                   corner & 4 ? local.maximum.z : local.minimum.z}));
  }
  for (const auto& catcher:gather.catchers)
    for (unsigned corner=0;corner<4;++corner)
      behind(catcher.placement.map({(corner&1 ? .5 : -.5)*catcher.plane.width,(corner&2 ? .5 : -.5)*catcher.plane.height,0}));
  if (!std::isfinite(depth) || (!k.orthographic && !(depth>std::max(view.near_depth(),1e-6)))) return std::nullopt;
  // The view-space point at `depth` that projects onto artboard pixel (u, v).
  const auto at=[&](double u, double v) {
    const double scale=k.orthographic ? 1 : depth;
    return to_world->map({(u-k.cx)/k.fx*scale,(v-k.cy)/k.fy*scale,depth});
  };
  const auto origin=at(0,0),x=at(1,0),y=at(0,1),z=to_world->map({0,0,depth+1});
  const auto o2=to_world->map({0,0,depth});
  core::SpatialMatrix placement;
  const double columns[4][3]{{x.x-origin.x,x.y-origin.y,x.z-origin.z},{y.x-origin.x,y.y-origin.y,y.z-origin.z},
                             {z.x-o2.x,z.y-o2.y,z.z-o2.z},{origin.x,origin.y,origin.z}};
  for (unsigned row=0;row<3;++row) for (unsigned column=0;column<4;++column)
    placement.m[row*4+column]=columns[column][row];
  for (const auto value:placement.m) if (!std::isfinite(value)) return std::nullopt;
  return placement;
}
SolidArtworkPlane camera_proxy_plane(const SolidArtworkPlane& physical, const core::SpatialMatrix& proxy) {
  auto result=physical;
  result.placement=core::compose(proxy,physical.placement);
  result.representation=ArtworkRepresentation::camera_proxy;
  result.participant=~0u;
  const auto& m=physical.placement.m;
  result.film_from_plane={m[0],m[1],m[3], m[4],m[5],m[7]};
  return result;
}
std::optional<core::Rect> projected_solid_bounds(const SolidGather& gather, const core::CameraView& view) {
  double left=std::numeric_limits<double>::infinity(),top=left,right=-left,bottom=-left;
  const auto camera=make_ray_camera(view,artboard_film(view));
  const auto include=[&](core::SpatialPoint point) {
    const auto pixel=core::project_spatial_point(view,point);
    if (!pixel || !std::isfinite(pixel->x) || !std::isfinite(pixel->y)) return false;
    double blur{};
    if (camera.lens_radius>0) {
      const auto depth=view.world_to_view.map(point).z;
      const auto denominator=camera.orthographic ? double(camera.lens_distance) : depth*camera.focus_depth;
      if (!(denominator>0)) return false;
      blur=camera.lens_radius*std::abs(depth-camera.focus_depth)/denominator;
    }
    const auto rx=blur*std::abs(camera.fx),ry=blur*std::abs(camera.fy);
    left=std::min(left,pixel->x-rx);right=std::max(right,pixel->x+rx);
    top=std::min(top,pixel->y-ry);bottom=std::max(bottom,pixel->y+ry);
    return true;
  };
  for (std::size_t n=0;n<gather.objects.size();++n) {
    const auto& object=gather.objects[n];
    const auto local = local_object_bounds(object, gather.object_bounds[n]);
    for (unsigned corner=0;corner<8;++corner) {
      const core::SpatialPoint p{corner & 1 ? local.maximum.x : local.minimum.x,
                                corner & 2 ? local.maximum.y : local.minimum.y,
                                corner & 4 ? local.maximum.z : local.minimum.z};
      if (!include(object.placement.map(p))) return std::nullopt;
    }
  }
  for (const auto& catcher:gather.catchers)
    for (unsigned corner=0;corner<4;++corner) {
      const core::SpatialPoint p{(corner&1 ? .5 : -.5)*catcher.plane.width,(corner&2 ? .5 : -.5)*catcher.plane.height,0};
      if (!include(catcher.placement.map(p))) return std::nullopt;
    }
  for (const auto& card:gather.cards)
    for (unsigned corner=0;corner<4;++corner)
      if (!include(card.placement.map({corner&1 ? card.bounds.width : 0,corner&2 ? card.bounds.height : 0,0})))
        return std::nullopt;
  if (!(right>left) || !(bottom>top)) return std::nullopt;
  const core::Rect ideal{left,top,right-left,bottom-top};
  // A lens camera's rays see them at their distorted projection (ray_camera.hpp), like its cards.
  if (const auto lens=core::camera_view_lens(view))
    return core::SpatialLens{*lens,core::lens_ideal_limit(lens->model,lens->terms())}.distorted_bounds(ideal);
  return ideal;
}
core::EvaluatedScene filter_scene_items(const core::EvaluatedScene& scene, const std::vector<bool>& keep,
    bool keep_damage) {
  core::EvaluatedScene result=scene;
  const auto& items=scene.items.view();
  // before[i]: kept items preceding index i.
  std::vector<std::size_t> before(items.size()+1,0);
  std::vector<core::DrawItem> kept;
  for (std::size_t n=0;n<items.size();++n) {
    const bool retained=n<keep.size() && keep[n];
    before[n+1]=before[n]+(retained ? 1 : 0);
    if (retained) kept.push_back(items[n]);
  }
  result.items=std::move(kept);
  result.paint_scopes.clear();
  core::Layer3DSceneRemap remap;
  remap.items.resize(items.size());
  remap.paint_scopes.resize(scene.paint_scopes.size());
  for (const auto& board:scene.artboards) remap.retained_artboards.push_back(board.id);
  for (std::size_t n=0;n<items.size();++n) if (n<keep.size() && keep[n]) remap.items[n]=before[n];
  for (std::size_t n=0;n<scene.paint_scopes.size();++n) {
    auto scope=scene.paint_scopes[n];
    if (scope.begin>items.size() || scope.end>items.size()) continue;
    scope.begin=before[scope.begin]; scope.end=before[scope.end];
    // Empty boundaries still carry hierarchy position and layer appearance.
    remap.paint_scopes[n]=result.paint_scopes.size();
    result.paint_scopes.push_back(std::move(scope));
  }
  if (scene.layers_3d) result.layers_3d=core::remap_layer_3d_scene(*scene.layers_3d,remap);
  result.spatial_runs.clear();
  for (const auto& run:scene.spatial_runs) {
    if (run.begin>items.size() || run.end>items.size()) continue;
    core::SpatialRun next{before[run.begin],before[run.end],{}};
    for (const auto& fragment:run.fragments) {
      if (fragment.item>=items.size() || !(fragment.item<keep.size() && keep[fragment.item])) continue;
      auto copy=fragment; copy.item=before[fragment.item];
      next.fragments.push_back(std::move(copy));
    }
    if (next.begin<next.end) result.spatial_runs.push_back(std::move(next));
  }
  result.dirty_item_indices.clear();
  if (keep_damage && !scene.full_redraw) {
    for (const auto index:scene.dirty_item_indices)
      if (index<items.size() && index<keep.size() && keep[index]) result.dirty_item_indices.push_back(before[index]);
  } else { result.dirty_region.reset(); result.full_redraw=true; }
  result.paint_identity=std::make_shared<const std::uint8_t>(0);
  return result;
}
}
