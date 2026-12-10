#include "solid_scene_cache.hpp"
#include "gltf_mesh_transport.hpp"
#include "gltf_material_transport.hpp"
#include "primary_composition.hpp"
#include "color.hpp"
#include "scene_lights.hpp"
#include "displacement_groups.hpp"
#include "vecto/core/solid_color.hpp"
#include "vecto/core/content_fingerprint.hpp"
#include "vecto/core/gltf_spatial.hpp"
#include <cstring>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <limits>
#include <optional>
#include <stdexcept>

namespace vecto::solid {
namespace {
std::uint64_t source_identity(const core::Uuid& owner, std::uint64_t instance) {
  std::uint64_t source=14695981039346656037ull;
  for (const unsigned char c:owner.text()) source=(source^c)*1099511628211ull;
  source=(source^instance)*1099511628211ull;
  return source ? source : 1;
}
Transform world_transform(const core::SpatialMatrix& placement) {
  const auto world=core::compose(world_from_artboard(),placement);
  Transform result;
  for (unsigned n=0;n<12;++n) result.values[n]=float(world.m[n]);
  return result;
}
// The unit quad (local x,z in [-1,1], normal +y) spanning a plane's [0,w]x[0,h]:
// texture u follows x and v follows z (texture_sampling.hpp hit_canvas).
Transform plane_transform(const SolidArtworkPlane& plane) {
  const core::SpatialMatrix quad{{plane.width/2,0,0,plane.width/2, 0,0,plane.height/2,plane.height/2,
                                  0,1,0,0, 0,0,0,1}};
  return world_transform(core::compose(plane.placement,quad));
}
Material artwork_material(std::uint32_t texture, bool holdout) {
  Material material;
  material.color={1,1,1};material.roughness=.6f;
  material.thin_walled=true;material.holdout=holdout;material.canvas_texture=texture;
  return material;
}
// A catcher is traced a hair in front of its plane (toward its front, local -Z), so
// artwork on the same plane lies behind it for camera rays and its shadows land on it.
constexpr double kCatcherFrontOffset=.05; // artboard pixels
// The unit quad (local x,z in [-1,1], normal +y) as a catcher's centred plane.
Transform catcher_transform(const SolidCatcher& catcher) {
  const core::SpatialMatrix quad{{catcher.plane.width/2,0,0,0, 0,0,catcher.plane.height/2,0,
                                  0,1,0,-kCatcherFrontOffset, 0,0,0,1}};
  return world_transform(core::compose(catcher.placement,quad));
}
// Authored lengths are artboard pixels; the renderer's material lengths are world units.
// Colours are transported in the document's rendering space.
Material surface_material(const core::SolidMaterialIntent& authored,const core::AmbientOcclusionIntent& ao,
    core::RenderingSpace space) {
  const auto source=core::color_in_space(authored.base_color,core::ColorSpace::linear_srgb);
  const auto rgb=convert_rgb({float(source.red),float(source.green),float(source.blue)},
      color::rgb_transform(color::LinearRgbSpace::rec709,color::rendering_rgb_space(space)));
  // Reflectance is physical only within [0,1]; edits refuse colours outside the rendering
  // space (core::valid_solid_color), so this clamp only absorbs rounding.
  const auto unit=[](float value) { return std::clamp(value,0.f,1.f); };
  Material material;
  material.color={unit(rgb.x),unit(rgb.y),unit(rgb.z)};
  material.opacity=unit(float(source.alpha));
  material.roughness=float(authored.roughness);material.metalness=float(authored.metalness);
  material.coat=float(authored.coat);material.transmission=float(authored.transmission);material.ior=float(authored.ior);
  material.subsurface_weight=float(authored.subsurface_weight);
  material.subsurface_radius=std::clamp(float(authored.subsurface_radius)*kWorldUnitsPerPixel,.0001f,10000.f);
  material.ao_strength=float(ao.strength);
  material.ao_radius=std::min(float(ao.radius)*kWorldUnitsPerPixel,10000.f);
  return material;
}
Material surface_material(const core::SolidIntent& solid,core::RenderingSpace space) {
  if (!core::valid_solid(solid)) throw std::runtime_error("Invalid 3D settings");
  return surface_material(solid.material,solid.ao,space);
}
Material catcher_material(const core::PlaneIntent& plane,core::RenderingSpace space) {
  if (!core::valid_plane(plane)) throw std::runtime_error("Invalid shadow catcher settings");
  auto material=surface_material(plane.material,plane.ao,space);
  material.opacity*=float(plane.opacity);material.thin_walled=true;
  return material;
}
// The unit quad (local x,z in [-1,1], normal +y) as a light's centred rectangle: the
// quad's normal is the light's local +Z, its emission axis.
Transform light_transform(const SolidLight& light) {
  const core::SpatialMatrix quad{{light.light.width/2,0,0,0, 0,0,light.light.height/2,0,
                                  0,1,0,0, 0,0,0,1}};
  return world_transform(core::compose(light.placement,quad));
}
// Appends a light's emitter instance and its emission material. Radiance follows the
// lab: power (W at unit RGB) times the colour's alpha over pi times the world area.
void append_light(Scene& scene,const SolidLight& source,std::uint32_t mesh,std::uint64_t identity) {
  const auto& light=source.light;
  if (!core::valid_area_light(light)) throw std::runtime_error("Invalid area light settings");
  const auto material=static_cast<std::uint32_t>(scene.materials.size());
  append_area_light(scene,{identity,mesh,material,light_transform(source)});
  auto& emitter=scene.lights.back();
  constexpr double radians=3.14159265358979323846/180;
  emitter.spread_sine=float(std::sin(light.spread*radians/2));
  emitter.spread_cosine=light.spread==180 ? 0.f : float(std::cos(light.spread*radians/2));
  emitter.scrim=light.scrim;
  emitter.feather=float(light.feather/100);
  emitter.tilt_u=float(std::sin(light.tilt_horizontal*radians));
  // The quad's +V basis is the light's local +Y (down on the page): a positive vertical
  // tilt brightens the light's upper edge.
  emitter.tilt_v=-float(std::sin(light.tilt_vertical*radians));
  const auto radiance=light.power*light.color.alpha/(3.14159265358979323846*double(emitter.area));
  const auto rgb=core::solid_color_rgb(light.color,scene.rendering_space);
  Material emission;
  emission.emission={float(std::max(0.0,rgb[0])*radiance),float(std::max(0.0,rgb[1])*radiance),
                     float(std::max(0.0,rgb[2])*radiance)};
  scene.materials.push_back(emission);
}
}
SolidSceneCache::SolidSceneCache(std::size_t budget_bytes,double tolerance,std::shared_ptr<RenderBudget> budget)
    : resources_(std::make_shared<SolidResourceStore>(budget_bytes,tolerance)) {
  if (budget) resources_->ledger=std::move(budget);
}
SolidSceneChange SolidSceneCache::update(const SolidFrameInput& input) {
  auto& resources=*resources_;
  resources.stats_.mesh_builds=resources.stats_.basis_builds=0;resources.stats_.mesh_ms=0;
  Scene next;next.budget=resources.ledger;
  // The storage of the scene before the previous one: object particles refill a hundred
  // megabytes of instances every frame, which fresh memory would make several times slower.
  next.instances=std::move(spare_instances_);
  next.instances.clear();
  next.rendering_space=input.rendering_space;
  next.bounces=input.settings.bounces;
  next.dicing_rate=input.settings.dicing_rate;
  next.texel_budget=input.artwork_texel_budget;
  next.primary=input.primary_region;
  // Model textures that together exceed the layer's budget are all stored smaller, by the same
  // number of mip levels, before any of them is read.
  {
    SourceTextureSizes sizes;
    for (const auto& object:input.objects) sizes.add(object);
    for (const auto& batch:input.instance_batches) {
      if (!batch) continue;
      for (const auto& shape:batch->shapes) {
        for (const auto& piece:shape.pieces) sizes.add(piece);
      }
    }
    next.source_texture_level=sizes.level(next.source_pixel_budget);
  }
  const auto identity=[&](const core::Uuid& owner,std::uint32_t participant,std::uint64_t fragment)->std::uint64_t {
    if (!input.primary_program || participant>=input.primary_program->participants.size())
      return source_identity(owner,fragment);
    const auto lifetime=core::Layer3DParticipantIdHash{}(input.primary_program->participants[participant].id);
    const auto value=(std::uint64_t(lifetime)^fragment)*1099511628211ull;
    return value ? value : std::uint64_t{1};
  };
  const auto primary=[&](Instance& instance,std::uint32_t index) {
    if (!input.primary_program || index>=input.primary_program->participants.size()) return;
    const auto& participant=input.primary_program->participants[index];
    const auto seed=std::uint64_t(core::Layer3DParticipantIdHash{}(participant.id));
    instance.primary_seed=std::uint32_t(seed^(seed>>32));
    if (!instance.primary_seed) instance.primary_seed=1;
    instance.primary_region=participant.region;instance.participant=index;instance.paint_tie=participant.paint_tie;
    instance.primary_opacity=participant.opacity;instance.primary_blend=participant.blend;
  };
  next.materials.clear();
  std::vector<std::pair<Vec3,Vec3>> bounds;
  std::vector<core::SpatialMatrix> placements;
  std::array<float,6> proxy_map{1,0,0, 0,1,0};
  std::unordered_map<const Mesh*,std::uint32_t> indices;
  // One meshed surface and its material: an object's, or a piece's of an instance batch.
  struct Surface {
    std::shared_ptr<const Mesh> mesh;
    std::uint32_t mesh_index{}, material{};
    Vec3 low{}, high{};  // The mesh-local box, grown by a displacement's reach.
    float reach{};       // How far a displaced surface leaves the mesh's vertices.
  };
  // Empty for a failed procedural surface, which must not discard its healthy neighbours:
  // nothing of it has been appended to the scene then.
  const auto add_surface=[&](const SolidFrameObject& object)->std::optional<Surface> {
    if (!object.path && !object.gltf) throw std::runtime_error("missing filled area");
    const SolidResourceStore::MeshEntry* mesh_entry{};
    try {
      mesh_entry = &resources.mesh(object);
    } catch (const RenderBudgetExceeded&) {
      throw;
    } catch (const std::runtime_error&) {
      if (!object.parametric_3d) {
        throw;
      }
      return std::nullopt;
    }
    const auto& entry = *mesh_entry;
    const auto material=std::uint32_t(next.materials.size());
    // glTF slots and 3D primitives shade with their resolved Material (Material tags);
    // extruded Solids keep their own 3D material.
    const bool tagged=object.gltf || object.parametric_3d;
    next.materials.push_back(tagged ? gltf_surface_material(object,next.rendering_space) :
        surface_material(object.solid,next.rendering_space));
    // A primitive mesh without texture coordinates shows its Material untextured.
    if(object.gltf || (object.parametric_3d && !entry.mesh->surface.empty()))
      bind_gltf_material(next.materials.back(),object,next,resources,input.material_artwork);
    // Object space: document pixels of the mesh's own frame. Paths and primitives are meshed
    // in document pixels; glTF meshes in source metres, Y up (gltf_source_to_spatial).
    auto& object_space=next.materials.back().program_object;
    if (object.gltf) {
      const auto source=core::gltf_source_to_spatial();
      const double units=object.object_pixels_per_unit>0 ? object.object_pixels_per_unit : source.m[0];
      object_space[0]=float(units);
      object_space[1]=float(source.m[5]<0 ? -units : units);
      object_space[2]=float(source.m[10]<0 ? -units : units);
    } else {
      const double units=object.object_pixels_per_unit>0 ? object.object_pixels_per_unit : 1.;
      object_space[0]=object_space[1]=object_space[2]=float(units);
    }
    // Texture Coordinate Generated: the mesh's own box, before any displacement.
    set_program_generated(next.materials.back(),entry.low,entry.high);
    // Clone Info: the Cloner member this object is.
    if (object.clone) std::copy(object.clone->begin(),object.clone->end(),next.materials.back().program_clone);
    auto shown=entry.mesh;
    auto low=entry.low,high=entry.high;
    float reach=0;
    if (tagged) {
      // Displacement (SG-007) is in World units; the object's scale turns it into mesh-local units.
      const double scale=transform_scale(world_transform(object.placement));
      float moved=0;
      // A constant Displacement moves the whole surface along its normals: no dicing.
      const auto& constant=next.materials.back();
      if (constant.displacement_offset!=0 && !entry.mesh->vertices.empty()) {
        const auto offset=float(double(constant.displacement_offset)/scale);
        shown=resources.offset_mesh(entry.mesh,offset);
        moved+=std::abs(offset);
      }
      // A varying one is diced by the tracers (diced_mesh.hpp): values 0..1 move the surface by
      // at most the farther end from Midlevel.
      if (const auto& bound=next.materials.back(); material_displaces(next,bound)) {
        const auto local=float(std::abs(double(bound.displacement_scale)/scale));
        reach=local*std::max(std::abs(bound.displacement_midlevel),std::abs(1-bound.displacement_midlevel));
        moved+=reach;
      }
      low={low.x-moved,low.y-moved,low.z-moved};
      high={high.x+moved,high.y+moved,high.z+moved};
    }
    const auto [index,added]=indices.emplace(shown.get(),std::uint32_t(next.meshes.size()));
    if (added) next.meshes.push_back(shown);
    return Surface{shown,index->second,material,low,high,reach};
  };
  const auto receives_shadows=[](const SolidFrameObject& object) {
    return object.gltf ? object.gltf->settings.receive_shadows : object.solid.receive_shadows;
  };
  // Ray visibility of an object: camera rays and all secondary rays are traversal mask bits,
  // the kinds of secondary ray are skipped at the hit (Instance::hidden_rays).
  struct Rays {std::uint8_t mask,hidden;};
  const auto rays=[](const SolidFrameObject& object) {
    const auto& visibility=object.gltf ? object.gltf->settings.visibility : object.solid.visibility;
    Rays result{};
    if (visibility.primary) result.mask|=kVisibilityCamera;
    if (!visibility.secondary) return result;
    result.mask|=kVisibilityPhysical;
    if (!visibility.shadows) result.hidden|=kHiddenShadow;
    if (!visibility.ao) result.hidden|=kHiddenAo;
    if (!visibility.reflections) result.hidden|=kHiddenReflection;
    if (!visibility.refractions) result.hidden|=kHiddenRefraction;
    if (!visibility.diffuse) result.hidden|=kHiddenDiffuse;
    return result;
  };
  for (const auto& object:input.objects) {
    try {
      const auto surface=add_surface(object);
      if (!surface) continue;
      next.instances.push_back({identity(object.owner,object.participant,object.instance),surface->mesh_index,
          surface->material,world_transform(object.placement)});
      auto& added=next.instances.back();
      added.receive_shadows=receives_shadows(object);
      const auto seen=rays(object);
      added.visibility_mask=seen.mask;
      added.hidden_rays=seen.hidden;
      // A Material with Shadow Catcher on makes this mesh a catcher (shader-graph.md 4.5).
      if (object.gltf || object.parametric_3d) {
        if (const auto* resolved=solid_frame_surface(object); resolved && resolved->surface.shadow_catcher) {
          added.shadow_catcher=true;
          added.shadows_on_transparent=resolved->surface.shadows_on_transparent;
          // A receiver's shadow is its lit response with and without the objects: an unlit
          // surface (a point-cloud Mesh's imported Surface) would answer the same to both.
          // Camera rays never shade a catcher, so Unlit has nothing else to show here.
          next.materials[added.material].unlit=false;
        }
      }
      primary(added,object.participant);
      bounds.emplace_back(surface->low,surface->high);
      placements.push_back(object.placement);
    } catch (const std::exception& error) {
      resources.evict();
      throw std::runtime_error("3D object "+object.owner.text()+": "+error.what());
    }
  }
  // Object particles: the pieces of a batch's shapes are meshed like objects, once per shape,
  // whatever the number of particles; one pass per batch then adds their copies.
  struct Batch {
    const SolidInstanceBatch* source{};
    std::vector<BatchShape> shapes;
  };
  std::vector<Batch> batches;
  std::size_t batch_instances=0;
  unit_shapes_.begin();
  for (const auto& source:input.instance_batches) {
    if (!source || source->instances.empty()) continue;
    Batch batch{source.get(),{}};
    batch.shapes.reserve(source->shapes.size());
    for (const auto& shape:source->shapes) {
      auto& resolved=batch.shapes.emplace_back();
      for (const auto& piece:shape.pieces) {
        try {
          const auto surface=add_surface(piece);
          if (!surface) continue;
          const auto seen=rays(piece);
          resolved.pieces.push_back({surface->mesh,surface->mesh_index,surface->material,receives_shadows(piece),
              piece.placement,surface->reach,seen.mask,seen.hidden});
        } catch (const std::exception& error) {
          resources.evict();
          throw std::runtime_error("3D object "+piece.owner.text()+": "+error.what());
        }
      }
      if (!resolved.pieces.empty()) resolved.unit=unit_shapes_.find(resolved.pieces);
    }
    batch_instances+=batch_instance_count(*source,batch.shapes);
    batches.push_back(std::move(batch));
  }
  unit_shapes_.finish();
  next.instances.reserve(next.instances.size()+batch_instances);
  for (const auto& batch:batches) {
    const auto& source=*batch.source;
    Instance participant;
    primary(participant,source.participant);
    // A fragment of its own, apart from the render fragments of the owner's objects.
    const auto batch_identity=identity(source.owner,source.participant,0xffffffe0u);
    const auto added=append_batch_instances(next.instances,source,batch.shapes,participant,batch_identity,next.particles);
    if (added.any) {
      // One box for all copies: it holds each of them, so the nearest depth stays a lower bound.
      bounds.emplace_back(added.low,added.high);
      placements.push_back(source.placement);
    }
  }
  // Artwork planes: one shared quad mesh; textures by identity, so an unchanged
  // artwork never re-uploads. Only camera-visible planes join the depth bounds.
  for (const auto& plane:input.artwork) {
    if (!plane.texture || !(plane.width>0) || !(plane.height>0) || !plane.texture->width || !plane.texture->height) continue;
    const auto [index,added]=indices.emplace(resources.plane_mesh_.get(),std::uint32_t(next.meshes.size()));
    if (added) next.meshes.push_back(resources.plane_mesh_);
    auto found=std::ranges::find(next.textures,plane.texture);
    if (found==next.textures.end()) {next.textures.push_back(plane.texture);found=next.textures.end()-1;}
    const auto material=std::uint32_t(next.materials.size());
    const auto mask=artwork_visibility(plane.representation);
    next.materials.push_back(artwork_material(std::uint32_t(found-next.textures.begin()),(mask & kVisibilityCamera)!=0));
    // Reserve a representation domain distinct from solids, catchers and lights.
    const auto fragment=identity(plane.owner,plane.participant,0xfffffff0u+std::uint32_t(plane.representation));
    Instance instance{fragment,index->second,material,plane_transform(plane)};
    instance.visibility_mask=mask;
    if (plane.representation==ArtworkRepresentation::camera_proxy) {
      // Texture (u,v) is the plane's (u width, v height): the camera's ideal artboard pixel through film_from_plane.
      const auto& f=plane.film_from_plane;
      instance.camera_proxy=true;
      const double map[6]{f[0]*plane.width,f[1]*plane.height,f[2], f[3]*plane.width,f[4]*plane.height,f[5]};
      for (unsigned n=0;n<6;++n) proxy_map[n]=float(map[n]);
    }
    primary(instance,plane.participant);
    if (plane.representation==ArtworkRepresentation::spatial_card)
      next.materials.back().opacity=instance.primary_opacity;
    next.instances.push_back(instance);
    if (mask & kVisibilityCamera) {
      bounds.emplace_back(Vec3{0,0,0},Vec3{float(plane.width),float(plane.height),0});
      placements.push_back(plane.placement);
    }
  }
  // Catchers share the quad mesh; camera rays pass through them (film_path.hpp). They
  // join the depth bounds so an unclipped view's rays start in front of them.
  for (const auto& catcher:input.catchers) {
    if (!(catcher.plane.width>0) || !(catcher.plane.height>0)) continue;
    const auto [index,added]=indices.emplace(resources.plane_mesh_.get(),std::uint32_t(next.meshes.size()));
    if (added) next.meshes.push_back(resources.plane_mesh_);
    const auto material=std::uint32_t(next.materials.size());
    try { next.materials.push_back(catcher_material(catcher.plane,next.rendering_space)); }
    catch (const std::exception& error) { resources.evict(); throw std::runtime_error("Shadow catcher "+catcher.owner.text()+": "+error.what()); }
    Instance instance{identity(catcher.owner,catcher.participant,~1u),index->second,material,catcher_transform(catcher)};
    instance.shadow_catcher=true;instance.catcher_plane=true;
    instance.shadows_on_transparent=catcher.plane.shadows_on_transparent;
    primary(instance,catcher.participant);
    next.instances.push_back(instance);
    const auto w=float(catcher.plane.width/2),h=float(catcher.plane.height/2);
    bounds.emplace_back(Vec3{-w,-h,float(-kCatcherFrontOffset)},Vec3{w,h,0});
    placements.push_back(catcher.placement);
  }
  // Lights share the quad mesh; they are invisible to camera rays, so they stay out of
  // the depth bounds.
  for (const auto& light:input.lights) {
    const auto [index,added]=indices.emplace(resources.plane_mesh_.get(),std::uint32_t(next.meshes.size()));
    if (added) next.meshes.push_back(resources.plane_mesh_);
    try { append_light(next,light,index->second,identity(light.owner,light.participant,~2u)); }
    catch (const std::exception& error) { resources.evict(); throw std::runtime_error("Area light "+light.owner.text()+": "+error.what()); }
  }
  // An authored environment source replaces the neutral sky: None, and an Image or
  // preset that could not be resolved (EnvironmentCache::error), light nothing.
  if (input.environment || input.environment_source) { next.environment_low={};next.environment_high={}; }
  if (input.environment)
    next.environments.push_back({input.environment,input.environment_gain,input.environment_rotation,false});
  if (input.primary_region && input.primary_region->prefix &&
      std::ranges::find(next.textures,input.primary_region->prefix)==next.textures.end())
    next.textures.push_back(input.primary_region->prefix);
  if (input.primary_region && input.primary_region->receiver_backdrop &&
      std::ranges::find(next.textures,input.primary_region->receiver_backdrop)==next.textures.end())
    next.textures.push_back(input.primary_region->receiver_backdrop);
  for (const auto& texture:next.textures) next.allocations.push_back(resources.pin_texture(*texture));
  for (const auto& environment:next.environments) if (environment.map)
    next.allocations.push_back(resources.pin_environment(*environment.map));
  for(const auto& field:next.mapping_fields)next.allocations.push_back(resources.ledger->reserve(RenderAllocation::textures,(field.map->pixels ? field.map->pixels->size()*sizeof(float) : 0)));
  // Storage kept from a much larger scene goes back.
  if (next.instances.capacity()>2*next.instances.size()+1024) next.instances.shrink_to_fit();
  // Account conservatively for the builder and both backend binding copies.
  next.allocations.push_back(resources.ledger->reserve(RenderAllocation::scenes,4*(
      next.instances.capacity()*sizeof(Instance)+next.materials.capacity()*sizeof(Material)+next.lights.capacity()*sizeof(AreaLight))));
  SolidSceneChange change;
  change.meshes=next.meshes!=scene_.meshes;
  change.instances=next.instances!=scene_.instances;
  change.materials=next.mapping_fields!=scene_.mapping_fields || next.materials!=scene_.materials || next.textures!=scene_.textures ||
      next.lights!=scene_.lights || next.rendering_space!=scene_.rendering_space || !(next.bounces==scene_.bounces) ||
      next.texel_budget!=scene_.texel_budget || next.primary!=scene_.primary ||
      next.shader_words!=scene_.shader_words || next.shader_pool!=scene_.shader_pool ||
      next.shader_maps!=scene_.shader_maps ||
      next.particles.size()!=scene_.particles.size() ||
      (!next.particles.empty() &&
       std::memcmp(next.particles.data(),scene_.particles.data(),next.particles.size()*sizeof(next.particles[0]))!=0);
  const auto same_environment=[](const Environment& a,const Environment& b) {
    return a.map==b.map && a.gain==b.gain && a.rotation==b.rotation && a.background_visible==b.background_visible;
  };
  change.environment=next.environments.size()!=scene_.environments.size() ||
      !std::equal(next.environments.begin(),next.environments.end(),scene_.environments.begin(),same_environment) ||
      !(next.environment_low==scene_.environment_low) || !(next.environment_high==scene_.environment_high);
  spare_instances_=std::move(scene_.instances);
  scene_=std::move(next);
  instance_bounds_=std::move(bounds);
  instance_placements_=std::move(placements);
  proxy_map_=proxy_map;
  resources.evict();
  stats_=resources.stats_;stats_.cached_bytes=resources.bytes_;
  return change;
}
RayCamera SolidSceneCache::ray_camera(const core::CameraView& view, const FilmMapping& film) const noexcept {
  auto camera=make_ray_camera(view,film,nearest_depth(view));
  std::copy(proxy_map_.begin(),proxy_map_.end(),camera.proxy_map);
  return camera;
}
double SolidSceneCache::nearest_depth(const core::CameraView& view) const noexcept {
  double nearest=std::numeric_limits<double>::infinity();
  for (std::size_t n=0;n<instance_bounds_.size();++n) {
    const auto to_view=core::compose(view.world_to_view,instance_placements_[n]);
    const auto [low,high]=instance_bounds_[n];
    for (unsigned corner=0;corner<8;++corner) {
      const core::SpatialPoint p{corner&1 ? high.x : low.x,corner&2 ? high.y : low.y,corner&4 ? high.z : low.z};
      nearest=std::min(nearest,to_view.map(p).z);
    }
  }
  return std::isfinite(nearest) ? nearest : 0.0;
}
}
