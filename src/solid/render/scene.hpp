#pragma once
#include "vecto/core/shader_field_program.hpp"
#include "vecto/core/material_field_map.hpp"
#include "solid/geometry/solid_mesh.hpp"
#include "vecto/color/rgb_space.hpp"
#include "vecto/core/blend_mode.hpp"
#include "render_budget.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace vecto::solid {
struct PrimaryRegionInput;
// Adapter-neutral, owned snapshot. Meshes are solid-local (artboard pixels, see
// solid_mesh.hpp); instance transforms map to the renderer world: metres, +Y up,
// +Z toward the default viewer. Artboard spatial points (x right, y down, z away)
// map by kWorldFromArtboard: (x,-y,-z)/100, a rotation and a uniform scale that
// keep the transport's metre-scale ray offsets. Vendor vector/BVH types stay in
// the adapters.
inline constexpr float kWorldUnitsPerPixel = .01f;
struct Pixel { float r{}, g{}, b{}, a{}; };
struct SourcePixel { std::uint16_t r{},g{},b{},a{}; };
struct ExternalArtwork; // external_artwork.hpp
// Linear, premultiplied artwork; mip levels are contiguous, down to 1x1.
// Source pixels are disposable and explicitly tagged, never document intent.
// Presenter artwork arrives as `external` GPU memory instead: the NVIDIA renderer
// converts it on the device and `pixels` stays empty unless the presenter also read
// it back for the CPU renderer (see external_artwork.hpp).
struct CanvasTexture {
  core::RenderingSpace rendering_space{core::RenderingSpace::acescg};
  std::shared_ptr<const CanvasTexture> artwork_source; // Pins immutable capture for slot conversion.
  std::shared_ptr<const core::MaterialFieldMap> field_source; // Pins the evaluated revision used by raw upload.
  unsigned artwork_mode{}; // 0: associated card, 1: straight linear color, 2: straight encoded data.
  bool source_data{}; // Straight source-linear Rec.709 or numerical map; shader assigns meaning.
  // A Material channel capture (procedural-materials.md MAT-013): sized by its Output Size,
  // outside texel_budget; the render budget (RenderBudget) bounds its memory.
  bool material_channel{};
  unsigned width{}, height{};
  std::vector<Pixel> pixels;
  std::vector<SourcePixel> source_pixels; // F16 straight source maps, same precision as the linked GLTF renderer.
  std::shared_ptr<const ExternalArtwork> external;
  std::shared_ptr<RenderBudget::Reservation> reservation, host_reservation;
};
// Every canvas texture of a scene shares one memory budget, in texels of the whole
// level chain (16-byte Pixels, mips included). Producers lower every plane's scale by
// one factor to stay within it instead of dropping artwork (solid::fit_artwork_rasters).
// The interactive canvas: about 144 MiB, at most kCanvasArtworkMaxSide per side.
inline constexpr std::size_t kCanvasTexelBudget = 9'000'000;
inline constexpr unsigned kCanvasArtworkMaxSide = 1024;
// Final output (docs/features/solids-3d.md, "Output"): planes are rasterized at their
// projected output footprint; 64 Mi chain texels = 1 GiB of host texture memory (and
// the same on the NVIDIA device) per frame. A board plane near the largest Final output
// surface (application::maximum_output_pixels, 64 Mi pixels) plus cards is lowered by
// fit_artwork_rasters' common factor to fit it.
inline constexpr std::size_t kOutputTexelBudget = 64ULL*1024*1024;
// Longest texture side any scene accepts (the Final output surface axis limit).
inline constexpr unsigned kArtworkMaxSide = 16384;
// Original GLTF admission counts decoded base-level pixels; mip bytes also charge RenderBudget.
inline constexpr std::size_t kSourceMaterialPixelBudget=64ULL*1024*1024;
struct TextureView { const Pixel* pixels{}; unsigned width{}, height{}; const SourcePixel* source_pixels{}; };
inline TextureView texture_view(const CanvasTexture& texture) {
  return {texture.pixels.data(),texture.width,texture.height,texture.source_pixels.empty() ? nullptr : texture.source_pixels.data()};
}
struct SurfaceMap {
  std::uint32_t texture{~0u},uv{},channel{},secondary_channel{1};
  std::uint32_t field_texture{~0u},field_scale_texture{~0u};
  float field_scale_minimum[2]{},field_scale_extent[2]{};
  float field_from_artboard[6]{1,0,0,0,1,0};
  float field_minimum{},field_extent{},field_minimum_v{},field_extent_v{};
  float transform[6]{1,0,0,0,1,0};
  // Separate authored transforms: zero tag scale must never require inversion.
  float material_transform[6]{1,0,0,0,1,0};
  float tag_scale[2]{1,1},tag_offset[2]{},tag_rotation{};
  float field_minimum_rotation{},field_extent_rotation{};
  float normal_orientation[4]{1,0,0,1};
  bool derive_tangent{};
  int min_filter{9987},mag_filter{9729},wrap_s{10497},wrap_t{10497};
  float strength{1};
  friend bool operator==(const SurfaceMap&,const SurfaceMap&)=default;
};
// The values a hit shades with: a Material evaluated at one point, without the maps and
// source data that produced them. Paths carry this (TransportState), never a Material:
// the maps alone are 960 bytes that no shading stage reads.
struct ShadingMaterial {
  Vec3 color{.8f, .8f, .8f};
  float roughness{.35f}, metalness{}, transmission{}, ior{1.5f}, coat{}, opacity{1};
  Vec3 transmission_color{1, 1, 1};
  float transmission_depth{1};
  Vec3 emission{};
  bool thin_walled{}; // Derived from plane geometry, never a glass volume.
  // Canvas artwork: on the camera segment it composites unlit, and only in front of a
  // solid (the canvas shows it everywhere else, see transport_step.hpp). Secondary rays
  // (reflection, refraction, shadows, AO) see it as an ordinary surface.
  bool holdout{};
  // Disposable receiving-surface pass settings, never OpenPBR inputs.
  float ao_strength{}, ao_radius{1}; // radius in world metres
  float subsurface_weight{}, subsurface_radius{.1f}; // OpenPBR radius in world metres; color supplies the SSS tint.
  bool gltf{},unlit{};
  float occlusion{1};
  // The scene material this hit shades with (hit_material), for the per-material
  // SurfaceLayers that paths do not carry.
  std::uint32_t source{~0u};
  friend bool operator==(const ShadingMaterial&, const ShadingMaterial&) = default;
};
// OpenPBR inputs that are one value per material (a Material graph's per-frame layer
// settings, shader-graph.md 5.7). The defaults are OpenPBR's, so every other material shades
// as before. Colors are in the rendering space; thin_film_thickness is in micrometres.
struct SurfaceLayers {
  float diffuse_roughness{};
  float specular_weight{1};
  Vec3 specular_color{1,1,1};
  Vec3 coat_color{1,1,1};
  float coat_roughness{}, coat_ior{1.6f}, coat_darkening{1};
  float thin_film_weight{}, thin_film_thickness{.5f}, thin_film_ior{1.4f};
  friend bool operator==(const SurfaceLayers&, const SurfaceLayers&) = default;
};
struct Material : ShadingMaterial {
  std::uint32_t canvas_texture{~0u};
  Vec3 source_color{1,1,1},source_emission{};
  float source_to_working[9]{1,0,0,0,1,0,0,0,1};
  std::array<std::uint32_t,2> surface_identity{}; // Resolved document material/tag identity, never sampled values.
  bool double_sided{true};
  // The Filament viewport's draw pass (opaque, mask, blend) and mask cutoff. The path tracer
  // never reads them: Opacity is OpenPBR geometry_opacity there (source_opacity).
  unsigned alpha_mode{};
  float alpha_cutoff{.5f};
  SurfaceLayers layers;
  SurfaceMap base_map,metal_rough_map,normal_map,emissive_map,occlusion_map;
  // Displacement (shader-graph.md SG-007): the program's `displacement` segment moves the
  // renderer's diced copy of each mesh along its normals by (D - midlevel) * scale. The scale
  // is in World units (metres); diced_mesh.hpp converts it per mesh.
  float displacement_scale{};
  float displacement_midlevel{.5f};
  // A constant Displacement (SurfaceValues::displacement_offset) in World units: the scene
  // builder already moved the mesh's vertices by it (SolidResourceStore::offset_mesh), so the
  // tracers never apply it again.
  float displacement_offset{};
  // Material graph (docs/features/shader-graph.md 7.2): the program's words and pool rows in
  // Scene::shader_words / shader_pool; ~0u without a program.
  std::uint32_t program{~0u}, program_words{}, pool{}, pool_rows{};
  // Object Info Random (5.3): the shaded object's stable value in 0..1.
  float object_random{};
  // The program's texture slots (5.5): `program_map_count` samplers from `program_maps` in
  // Scene::shader_maps, slot for slot. Their transforms are identity: the program computes the
  // coordinate. The tag's Mapping applies to the UV inputs instead: `program_mapping` holds its
  // static transform, its scale, offset and rotation and, with a tag Field map, the Field
  // binding that source_local_mapping turns into a per-hit transform (identity material
  // transform; it never samples `texture`). `program_uv_set` is ~0u to keep each input's set.
  std::uint32_t program_maps{}, program_map_count{};
  SurfaceMap program_mapping;
  std::uint32_t program_uv_set{~0u};
  // Texture Coordinate Generated (shader-graph.md 5.3): Generated = Object position (document
  // space) x scale + offset, scale xyz then offset xyz; the shaded mesh's local bounding box,
  // an axis without extent reads 0.5 (scale 0).
  float program_generated[6]{0,0,0,.5f,.5f,.5f};
  // Object space (shader-graph.md 5.2): document pixels of the shaded mesh's own frame, before
  // its instance transform. Object = mesh-local position x program_object per axis (signed):
  // 1 for path Solids and 3D primitives (meshed in document pixels, Y down), and the glTF
  // source scale with Y and Z flipped for glTF meshes (metres, Y up; gltf_source_to_spatial).
  float program_object[3]{1,1,1};
  // Clone Info (shader-graph.md 5.3, SG_INPUT_CLONE): the shaded Cloner member's values, one
  // row per SG_CLONE_* channel: linear color + Opacity; Hue (degrees), Saturation, Lightness
  // shifts + Value; Index, Count, Normalized Index, Random; Position; Rotation; Scale. The
  // defaults are an object outside any Cloner.
  float program_clone[24]{1,1,1,1, 0,0,0,1, 0,1,0,0, 0,0,0,0, 0,0,0,0, 1,1,1,0};
  friend bool operator==(const Material&, const Material&) = default;
};
// Material::program_generated of a mesh-local box (`low`, `high`, mesh units): shader inputs
// read Object positions as local x program_object (shader_program_shading.hpp), so set
// program_object first.
inline void set_program_generated(Material& material, Vec3 low, Vec3 high) {
  const float lows[3]{low.x, low.y, low.z}, highs[3]{high.x, high.y, high.z};
  float minimum[3], extent[3];
  for (unsigned axis=0;axis<3;++axis) {
    const float factor=material.program_object[axis];
    minimum[axis]=std::min(lows[axis]*factor, highs[axis]*factor);
    extent[axis]=(highs[axis]-lows[axis])*std::abs(factor);
  }
  for (unsigned axis=0;axis<3;++axis) {
    const bool flat=!(extent[axis]>1e-6f) || !std::isfinite(extent[axis]) || !std::isfinite(minimum[axis]);
    material.program_generated[axis]=flat ? 0.f : 1.f/extent[axis];
    material.program_generated[3+axis]=flat ? .5f : -minimum[axis]/extent[axis];
  }
}
// Row-major affine world-from-local matrix. Rays retain their world-distance
// parameter through traversal; geometric normals use the inverse transpose.
struct Transform {
  float values[12]{1,0,0,0, 0,1,0,0, 0,0,1,0};
  friend bool operator==(const Transform&, const Transform&) = default;
};
// Whether rays can be taken through a finite transform and back: its determinant is not tiny,
// or it is small as a whole and well conditioned. A copy of a large mesh at a small size (an
// object particle) has a determinant far below any fixed bound, and nothing is wrong with it.
inline bool invertible_transform(const Transform& transform) {
  const auto& m=transform.values;
  const double determinant=double(m[0])*(double(m[5])*m[10]-double(m[6])*m[9])-
      double(m[1])*(double(m[4])*m[10]-double(m[6])*m[8])+
      double(m[2])*(double(m[4])*m[9]-double(m[5])*m[8]);
  const double volume=std::abs(determinant);
  if (volume>=1e-12) return true;
  // The longest row: how far the transform stretches a unit length at most, within a factor.
  double stretch2=0;
  for (unsigned row=0;row<3;++row) {
    const double x=m[row*4],y=m[row*4+1],z=m[row*4+2];
    const double length2=x*x+y*y+z*z;
    if (length2>stretch2) stretch2=length2;
  }
  const double stretch=std::sqrt(stretch2);
  return stretch>=1e-6 && volume>=1e-3*stretch2*stretch;
}
// Instance participation; an active query selects exactly one of these bits.
inline constexpr std::uint8_t kVisibilityCamera=0x01;
inline constexpr std::uint8_t kVisibilityPhysical=0x02;
inline constexpr std::uint8_t kVisibilityBoth=0x03;
// Receiver baselines (primary_path.hpp) query only catchers and emitters: traversal
// skips every ordinary object instead of the walk stepping through its surfaces.
inline constexpr std::uint8_t kVisibilityBaseline=0x04;
// Kinds of secondary ray an instance stays out of (Instance::hidden_rays; the ray visibility
// of its object, core::RayVisibilityIntent). Camera rays, and all secondary rays at once, are
// its traversal mask's instead (visibility_mask without kVisibilityCamera or kVisibilityPhysical).
inline constexpr std::uint8_t kHiddenShadow=0x01;
inline constexpr std::uint8_t kHiddenAo=0x02;
inline constexpr std::uint8_t kHiddenReflection=0x04;
inline constexpr std::uint8_t kHiddenRefraction=0x08;
inline constexpr std::uint8_t kHiddenDiffuse=0x10;
struct Instance {
  // Stable source-object identity, independent of mesh/instance array ordering.
  std::uint64_t source_id{};
  std::uint32_t mesh{}, material{};
  Transform world_from_local;
  std::uint32_t light_index{~0u};
  // A shadow catcher: invisible to camera rays, it receives the shadows and added
  // light of the scene (film_path.hpp); every other ray sees an ordinary surface.
  bool shadow_catcher{};
  // Its shadows also cover transparent canvas areas; otherwise only artwork traced
  // behind it.
  bool shadows_on_transparent{true};
  std::uint8_t visibility_mask{kVisibilityBoth};
  // Receive Shadows (solid.receive_shadows, gltf.receive_shadows; gaussian-splats.md 7): off,
  // the raster preview neither shadows it nor lets Gaussian Splat shadows reach it. The path
  // tracer does not read it.
  bool receive_shadows{true};
  std::uint32_t primary_region{~0u}, participant{~0u}, paint_tie{};
  float primary_opacity{1};
  core::BlendMode primary_blend{core::BlendMode::normal};
  // The film camera's receiver proxy (ArtworkRepresentation::camera_proxy): a lens camera's rays see its
  // texels through RayCamera::proxy_map (texture_sampling.hpp hit_canvas). In the padding: no larger instance.
  bool camera_proxy{};
  // One of several instances of its participant that are separate things to look through (object
  // particles): a camera sample that misses its coverage goes on to the participant's other
  // instances (primary_path.hpp), and `primary_seed` is this instance's own.
  bool participant_shared{};
  // A Shadow Catcher object's plane (shadow_catcher set too); a mesh whose Material is a
  // shadow catcher leaves it false, so plane-only consumers (catcher_shadow_source.cpp) skip it.
  // In the padding: no larger instance.
  bool catcher_plane{};
  std::uint32_t primary_seed{}; // Participant lifetime, independent of render fragments.
  // Multiply the material's base colour and opacity at every hit (texture_sampling.hpp), as if the
  // instance had its own material. The tint is linear, in the scene's rendering space; scattering
  // clamps the product to [0,1].
  Vec3 tint{1,1,1};
  float opacity{1};
  // An Object-particle copy whose Material reads its particle (shader-graph.md SG-006): its index
  // in Scene::particles; ~0u otherwise (Particle Info then reads its mesh defaults).
  std::uint32_t particle{~0u};
  // kHidden* bits: shadow and AO queries cross the instance as if it were not there, and a
  // reflection, refraction or diffuse ray passes through it (transport_step.hpp). In the
  // padding: no larger instance.
  std::uint8_t hidden_rays{};
  friend bool operator==(const Instance&, const Instance&) = default;
};
// The NVIDIA kernels read the host's instance array as it is.
static_assert(sizeof(Instance)==120 && alignof(Instance)==8);
struct DicedMeshView; // diced_mesh.hpp
struct BevelNode; // bevel_bvh.hpp
struct MeshView {
  const Vec3* vertices;
  const Triangle* triangles;
  const Vec3* normals{};
  const Triangle* normal_triangles{};
  const SurfaceVertex* surface{};
  // Set on a mesh diced for Displacement (SG-007): vertices, triangles and normals are the
  // displaced micro-mesh, and texture coordinates come from the base mesh (surface_hit).
  const DicedMeshView* diced{};
  // The Bevel node's probe hierarchy over these triangles (bevel_bvh.hpp), set only on a mesh
  // whose instances' Material programs bevel; null elsewhere (Bevel then keeps sharp edges).
  const BevelNode* bevel_nodes{};
  const std::uint32_t* bevel_triangles{};
  // The Wireframe node's hidden edges, one byte per triangle (mesh_wire_edges.hpp), set only on
  // a mesh whose instances' Material programs read Wireframe; null: every edge shows.
  const std::uint8_t* hidden_edges{};
};
struct AreaLight {
  Vec3 center, half_u, half_v, normal;
  float area;
  std::uint32_t instance;
  float spread_sine{1}, spread_cosine{}; // Half-cone; sine zero is a delta emitter.
  bool scrim{};
  float feather{.65f}, tilt_u{}, tilt_v{}; // Normalized feather and signed gradients.
  friend bool operator==(const AreaLight&, const AreaLight&) = default;
};
// Walker alias entries: constant-time selection and matching solid-angle density.
struct EnvironmentAlias { float threshold{1},pdf{};std::uint32_t alternate{}; };
// Disposable scene-linear lat-long pixels and solid-angle-weighted sampling.
struct EnvironmentMap {
  unsigned width{}, height{};
  std::vector<Vec3> pixels;
  std::vector<EnvironmentAlias> sampling;
};
struct Environment {
  std::shared_ptr<const EnvironmentMap> map;
  float gain{1}, rotation{}; // radians about world +Y
  bool background_visible{true}; // Product scenes light and reflect without a visible backdrop.
};
struct EnvironmentView {
  const Vec3* pixels{};
  const EnvironmentAlias* sampling{};
  unsigned width{}, height{};
  float gain{1}, rotation{};
  bool background_visible{true};
};
inline EnvironmentView environment_view(const Environment& source) {
  const auto* map=source.map.get();
  return {map ? map->pixels.data() : nullptr,map ? map->sampling.data() : nullptr,
      map ? map->width : 0,map ? map->height : 0,source.gain,source.rotation,source.background_visible};
}
// Bounce budgets per ray type (layer 3D settings; at most max_bounces_per_type).
struct BounceLimits {
  std::uint8_t diffuse{10}, reflection{10}, refraction{10}, volume{10};
  friend bool operator==(const BounceLimits&, const BounceLimits&) = default;
};
class RenderBudget;
// An instance's traversal mask: physical catchers and emitters also join receiver baselines.
inline std::uint8_t traversal_mask(const Instance& instance, const Material& material) {
  const bool emits=material.emission.x>0 || material.emission.y>0 || material.emission.z>0;
  const bool baseline=(instance.visibility_mask & kVisibilityPhysical) && (instance.shadow_catcher || emits);
  return std::uint8_t(instance.visibility_mask | (baseline ? kVisibilityBaseline : 0));
}
struct Scene {
  struct MappingFields {std::uint32_t tag{};std::shared_ptr<const core::MaterialFieldMap> map;core::AffineTransform document_from_artboard;friend bool operator==(const MappingFields&,const MappingFields&)=default;};
  std::vector<MappingFields> mapping_fields;
  bool retain_primary_transport{true}; // Final output freezes prefixes and streams records.
  core::RenderingSpace rendering_space{core::RenderingSpace::acescg};
  BounceLimits bounces;
  // Shared, immutable meshes: instances of one mesh (clones) share its acceleration.
  std::vector<std::shared_ptr<const Mesh>> meshes;
  std::vector<Instance> instances;
  // Fixed fixture material slots are stable identities, not triangle attributes.
  std::vector<Material> materials = std::vector<Material>(6);
  std::vector<AreaLight> lights;
  Vec3 environment_low{.55f,.55f,.55f}, environment_high{1.05f,1.05f,1.05f};
  std::vector<Environment> environments;
  std::vector<std::shared_ptr<const CanvasTexture>> textures;
  // Material graph programs (Material::program): every program's words and pool rows.
  std::vector<std::uint32_t> shader_words;
  std::vector<float> shader_pool;
  // The particles Object-particle copies read (Instance::particle), in program World units.
  std::vector<core::shader::field::FieldParticle> particles;
  // Material graph texture slots (Material::program_maps).
  std::vector<SurfaceMap> shader_maps;
  // Chain texels all textures may use (kCanvasTexelBudget, or kOutputTexelBudget offline).
  std::size_t texel_budget{kCanvasTexelBudget};
  std::size_t source_pixel_budget{kSourceMaterialPixelBudget};
  // Model textures (glTF images, Image Texture nodes) that together exceed source_pixel_budget
  // are all stored this many mip levels smaller, so a layer with many large textures draws with
  // softer textures instead of not at all (source_texture_level()).
  unsigned source_texture_level{};
  // Dicing Rate (layer_3d.dicing_rate, SG-007): film pixels per micro-edge of displaced meshes.
  float dicing_rate{1};
  std::shared_ptr<const PrimaryRegionInput> primary;
  std::shared_ptr<RenderBudget> budget;
  std::vector<std::shared_ptr<const void>> allocations;
};
// Catcher output adds the receiver passes; any catcher instance selects it.
enum class PreviewOutput : std::uint32_t { beauty, catcher };
inline PreviewOutput scene_output(const std::vector<Instance>& instances) {
  for (const auto& instance : instances)
    if (instance.shadow_catcher) return PreviewOutput::catcher;
  return PreviewOutput::beauty;
}
// The most primary records one camera sample can hold: a path records each participant once
// (primary_path.hpp), however many instances the participant has.
inline unsigned primary_record_slots(const std::vector<Instance>& instances) {
  std::size_t participants=0;
  for (const auto& instance : instances) {
    if (instance.participant==~0u) continue;
    if (instance.participant>=participants) participants=std::size_t(instance.participant)+1;
  }
  return unsigned(participants<instances.size() ? participants : instances.size());
}
// Device choice is transient preview state, never document/animation intent.
enum class PreviewDevice : std::uint32_t { automatic, nvidia, cpu };
// Native hits use snapshot-local instance/primitive indices. Resolve source_id
// and material through the instance, never through acceleration structure order.
struct Hit {
  float distance{1e30f}; std::uint32_t triangle{~0u}, instance{~0u}; float u{},v{};
  // Set only on camera segments, including cutout crossings. Secondary queries project the posed hit.
  float artboard_x{},artboard_y{};
  bool primary_sample{};
};
// Scene-linear first-hit reflectance hint and face-forward world-space normal.
// Stochastic null surfaces are skipped; a miss has white albedo and zero normal.
struct DenoiserGuide { Vec3 albedo{}, normal{}; };
// A shadow catcher's camera sample, or the film's sum of them (catcher_composite.hpp).
// The canvas draws all artwork; along the camera ray it shows front artwork F, the
// receiver, artwork behind it X (as composited, through F) and transparency Y (the
// remaining transmittance). Rendering space, premultiplied.
//   baseline, with_objects: the receiver's lighting unshadowed (ordinary objects
//     filtered from the same BVH) and with every object, both times `weight`.
//   weight: how much of the receiver's added light the canvas shows: the front
//     transmittance, times the artwork coverage behind it unless Shadows on
//     Transparent Areas is on. Zero for samples that are not a receiver.
//   canvas: F + X + Y of receivers with Shadows on Transparent Areas (Y on every channel).
//   shaded: what the shadow darkens: X, plus Y with Shadows on Transparent Areas.
//   alpha: count of receivers with Shadows on Transparent Areas.
struct ReceiverLighting { Vec3 baseline{}, with_objects{}, canvas{}, shaded{}; float weight{}, alpha{}; };
// The receiver lighting estimates alone (the NVIDIA denoiser's filtered estimates).
struct ReceiverEstimate { Vec3 baseline{}, with_objects{}; };

} // namespace vecto::solid
