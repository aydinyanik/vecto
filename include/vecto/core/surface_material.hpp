#pragma once
#include "vecto/core/document_value_types.hpp"
#include "vecto/core/document_primitives.hpp"
#include "vecto/core/graph_texture_source.hpp"
#include "vecto/core/shader_program_ref.hpp"
#include "vecto/core/gltf_mapping.hpp"
#include "vecto/core/tracking_lens.hpp"
#include "vecto/core/projective_transform.hpp"
#include "vecto/core/effector_field_intent.hpp"
#include <optional>
#include <string>
#include <vector>

namespace vecto::core {
struct ImageIntent;
class Document;
[[nodiscard]] bool material_artwork_cycle(const Document&);
[[nodiscard]] bool material_texture_image_supported(const ImageIntent&) noexcept;
// The values of a Material graph's Surface Output that are the same at every shading point,
// with its settings (docs/features/shader-graph.md 4.5). Varying outputs come from the
// compiled program; a Material reads textures only through its graph.
struct SurfaceValues final {
  std::array<float,4> base_color{1,1,1,1};
  std::array<float,3> emissive{};
  float metallic{1},roughness{1},alpha_cutoff{.5f};
  bool double_sided{},unlit{};
  GltfAlpha alpha{};
  // Coat, Transmission and Subsurface 0..1, IOR 1..3; the subsurface radius is a document
  // length (SolidMaterialIntent's meaning and ranges).
  float coat{}, transmission{}, ior{1.5f};
  float subsurface_weight{}, subsurface_radius{10.f};
  // OpenPBR layer settings, one value per frame (graph_shader.hpp); the defaults are the
  // OpenPBR defaults, except Transmission Depth 0 (the color tints at the surface). Colors are
  // linear Rec.709; Transmission Depth is a document length, Thin Film Thickness nanometres.
  float diffuse_roughness{};
  float specular{1.f};
  std::array<float,3> specular_color{1,1,1};
  std::array<float,3> coat_color{1,1,1};
  float coat_roughness{}, coat_ior{1.6f}, coat_darkening{1.f};
  std::array<float,3> transmission_color{1,1,1};
  float transmission_depth{};
  float thin_film{}, thin_film_thickness{500.f}, thin_film_ior{1.4f};
  // Displacement (SG-007): the document distance between Displacement 0 and 1, and the
  // Displacement that leaves the surface in place. A varying Displacement is the program's
  // displacement segment; the renderers move each micro-vertex along its normal by
  // (value - displacement_midlevel) * displacement_scale.
  float displacement_scale{10.f}, displacement_midlevel{.5f};
  // A constant Displacement's offset in document units, (Displacement - Midlevel) * Scale:
  // every base vertex moves this far along its normal, nothing is diced. 0 when Displacement
  // varies (the segment carries it) or Scale is 0.
  float displacement_offset{};
  // The Occlusion setting (0..1): used AO = 1 - occlusion_strength * (1 - Occlusion Map). The
  // compiler already applies it to the program's occlusion output; kept for the inspector.
  float occlusion_strength{1.f};
  // Shadow Catcher setting (graph_shader.hpp kShaderShadowCatcher): the path tracer treats the
  // surface as a shadow catcher receiver; shadows_on_transparent as on a catcher plane.
  bool shadow_catcher{}, shadows_on_transparent{true};
  friend bool operator==(const SurfaceValues&, const SurfaceValues&) = default;
};
// Document resources, distinct from vector-fill materials. Every Material has a graph
// (shader-graph.md 4.2). An imported one records where it came from, so Reset to Imported can
// rebuild its graph from the immutable source.
struct SurfaceMaterial final {
  Uuid id;
  std::string name;
  Uuid reference;
  std::string source_revision;
  std::size_t source_index{};
  std::optional<NodeGraphTag> graph;
  friend bool operator==(const SurfaceMaterial&, const SurfaceMaterial&) = default;
};
struct SurfaceSlot final {
  Uuid reference;
  std::string revision;
  std::size_t node{}, primitive{};
  friend bool operator==(const SurfaceSlot&, const SurfaceSlot&) = default;
};
struct SurfaceMaterialTag final {
  Uuid id, owner, material;
  std::string name{"Material"};
  std::optional<SurfaceSlot> slot; // absent: All Slots
  bool enabled{true};
  GltfMapping mapping;
  std::vector<FieldAssignment> fields;
  friend bool operator==(const SurfaceMaterialTag&, const SurfaceMaterialTag&) = default;
};
struct DocumentSurfaceMaterials final {
  std::vector<Uuid> imported_references; // import manifest: deletion must not re-create assignments
  std::vector<SurfaceMaterial> items;
  std::vector<SurfaceMaterialTag> tags;
  friend bool operator==(const DocumentSurfaceMaterials&, const DocumentSurfaceMaterials&) = default;
};
struct MaterialFieldMap;
// One texture slot of a Material graph program as the renderers bind it (shader-graph.md 6.5):
// the source in the form a fixed slot uses (image, live capture key, group members, Material
// channel) with the slot's wrap, and whether it is read as Color or Data. A missing source
// leaves the binding empty and the slot reads the neutral value.
struct ShaderTextureBinding final {
  GltfTextureBinding binding;
  bool color{true};
  friend bool operator==(const ShaderTextureBinding&, const ShaderTextureBinding&) = default;
};

struct ResolvedSurfaceMaterial final {
  Uuid material, tag;
  SurfaceValues surface;
  std::shared_ptr<const GltfSource> texture_source;
  GltfMapping mapping;
  std::shared_ptr<const MaterialFieldMap> field_map{};
  AffineTransform document_from_film{}, document_from_artboard{};
  // Ideal film used by the Filament lens intermediate; the map remains in raw document pixels.
  AffineTransform field_artboard_from_film{};
  std::optional<TrackingLens> field_lens{};
  std::optional<ProjectiveTransform> field_projective_from_film{};
  // The Material graph compiled for this frame (shader-graph.md 6). `surface` carries the
  // Surface Output's constant values and settings (Alpha Mode, Alpha Cutoff, Double Sided,
  // Unlit); when a program is set, both renderers run it for the per-point values.
  ShaderProgramRef program{};
  // The program's texture table, slot for slot (empty without a program).
  std::vector<ShaderTextureBinding> program_textures{};
  // A Material displaces when its program has a non-empty SG_SEGMENT_DISPLACEMENT segment
  // (ShaderProgram::displaces) or surface.displacement_offset is not 0 (SG-007).
  friend bool operator==(const ResolvedSurfaceMaterial&, const ResolvedSurfaceMaterial&) = default;
};
[[nodiscard]] SurfaceValues fallback_surface_material(bool double_sided);
// Material texture files (ImageIntent::material_texture) that no Material reads any more
// through a graph texture node. A file two Materials share stays
// while either reads it. Returns whether any was removed.
bool remove_unused_texture_images(Document& document);
// A Material made in the document (New Material, Reset to Default): a light-grey glossy
// dielectric. Imports keep the glTF defaults, which a file may rely on.
[[nodiscard]] SurfaceValues new_surface_material();
// True for an object whose look comes from Material tags on itself (not on glTF slots):
// a parametric 3D primitive. Its single surface takes All Slots tags only.
[[nodiscard]] bool surface_material_object(const Document&, const Uuid& id);
}
