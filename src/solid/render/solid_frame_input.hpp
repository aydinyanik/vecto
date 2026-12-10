#pragma once
#include "vecto/core/tracking_lens.hpp"
// One path-tracer request: the evaluated solids of an artboard, its camera and the
// canvas film. Framework-free, gathered on the UI thread by pointer copies (the
// paths are the evaluator's shared immutable output), consumed on the render worker.
#include "adaptive_sampling.hpp"
#include "vecto/core/gltf_frame.hpp"
#include "render_identity.hpp"
#include "ray_camera_view.hpp"
#include "vecto/core/frame_occurrence.hpp"
#include "vecto/core/layer_3d_scene.hpp"
#include "vecto/core/canonical_path.hpp"
#include "vecto/core/document_value_types.hpp"
#include "vecto/core/area_light_intent.hpp"
#include "vecto/core/layer_3d_intent.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/plane_intent.hpp"
#include "vecto/core/rendering_space.hpp"
#include "vecto/core/solid_intent.hpp"
#include "vecto/core/parametric_3d.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace vecto::solid {
struct PrimaryCompositionProgram;
struct PrimaryRegionInput;
struct SolidFrameObject {
  core::Uuid owner;           // Object carrying the SolidIntent.
  std::uint32_t instance{};   // Render fragment within this evaluated participant.
  std::shared_ptr<const core::CanonicalPath> path; // Filled area, in path-local coordinates.
  core::SpatialMatrix placement;                   // Artboard spatial from path-local.
  core::SolidIntent solid;                         // Sampled at the frame's time.
  std::uint32_t participant{~0u};
  // Resolved assignments retain immutable Canvas Field maps and document-from-artboard placement.
  // Together with camera/film below these are the native shading projection inputs.
  std::shared_ptr<const core::GltfFrame> gltf{};
  std::size_t gltf_node{},gltf_primitive{};
  core::GltfBounds gltf_bounds{}; // Mesh-local source metres, before placement.
  // Material graph Object space (shader-graph.md 5.2): document pixels per mesh-local unit.
  // Zero keeps the source's own: 1 for paths and primitives, gltf_source_to_spatial for glTF
  // metres (whose Y and Z are flipped into document axes either way).
  double object_pixels_per_unit{};
  std::shared_ptr<const core::Parametric3DIntent> parametric_3d{};
  // A parametric primitive's resolved Material tag (DrawItem::surface_material); it shades
  // through the glTF material path, never through `solid.material`. Null: the fallback.
  std::shared_ptr<const core::ResolvedSurfaceMaterial> surface_material{};
  // A Cloner member's Clone Info values (Material::program_clone rows); empty outside Cloners.
  std::optional<std::array<float, 24>> clone{};
};
// The resolved Material an object shades with: its glTF slot's or its primitive's; null for
// extruded Solids, which keep their own 3D material.
[[nodiscard]] const core::ResolvedSurfaceMaterial* solid_frame_surface(const SolidFrameObject&);
// Object particles (particles-3d.md 8.7): every particle of a 3D Particle System's Object
// appearance is one copy of a shape. A shape is the meshed pieces of one object nested in the
// appearance owner; all of its copies share those meshes and one material per piece.
struct SolidInstanceShape {
  // `placement` maps a piece's mesh-local coordinates into the shape's own frame. The scene
  // builder then centres the pieces' union box on the origin and scales it uniformly to a
  // longest edge of 1 (the unit shape). `participant` is unused: the batch's applies.
  std::vector<SolidFrameObject> pieces;
};
struct SolidShapeInstance {
  // Row-major 3x4: batch space from the unit shape (the particle's position, rotation and Size).
  std::array<float, 12> placement{1,0,0,0, 0,1,0,0, 0,0,1,0};
  // Multiplies the pieces' base colour, linear in the request's rendering space; may exceed 1.
  std::array<float, 3> tint{1,1,1};
  float opacity{1};          // Multiplies the pieces' opacity.
  std::uint32_t shape{};     // Index in the batch's shapes.
  std::uint64_t identity{};  // The particle's identity: stable over its life, unique in the batch.
  // The particle its copy's Material reads (shader-graph.md SG-006), when `particle`: velocity in
  // the batch frame per second, age and lifespan in seconds, the two identity words.
  bool particle{};
  std::array<float, 3> velocity{};
  float age{}, lifetime{};
  std::uint32_t low{}, high{};
};
struct SolidInstanceBatch {
  core::Uuid owner;                // The 3D Particle System.
  std::uint32_t participant{~0u};  // Its primary-composition participant, as SolidFrameObject's.
  core::SpatialMatrix placement;   // Artboard spatial from batch space.
  std::vector<SolidInstanceShape> shapes;
  std::vector<SolidShapeInstance> instances;
  // Two batches of one owner with equal revisions hold equal shapes and instances.
  std::uint64_t revision{};
};
enum class ArtworkRepresentation : std::uint8_t { physical_artwork, camera_proxy, spatial_card };
[[nodiscard]] constexpr std::uint8_t artwork_visibility(ArtworkRepresentation representation) noexcept {
  switch (representation) {
    case ArtworkRepresentation::physical_artwork: return kVisibilityPhysical;
    case ArtworkRepresentation::camera_proxy: return kVisibilityCamera;
    case ArtworkRepresentation::spatial_card: return kVisibilityBoth;
  }
  return 0; // Invalid representations are rejected by scene validation.
}
// Ordinary artwork has two alpha-covered representations sharing one source texture:
// physical artboard-local z=0 for secondary rays, and a camera-only composition proxy.
// Spatial cards have one representation at their evaluated placement, seen by both.
// Camera artwork composites unlit (transport_step.hpp); only scattering clamps colour.
// Texture row 0 is the plane's top edge (y=0). Unique source textures share the request's
// artwork_texel_budget; artwork_raster maps their rounded extents onto their texels.
struct SolidMaterialArtwork final {
  core::Uuid owner;
  std::shared_ptr<const CanvasTexture> texture;
  friend bool operator==(const SolidMaterialArtwork&,const SolidMaterialArtwork&)=default;
};
struct SolidArtworkPlane {
  core::Uuid owner;              // Stable identity: the artboard or the card's owner.
  core::SpatialMatrix placement; // Artboard spatial from the plane's [0,width]x[0,height].
  double width{}, height{};
  std::shared_ptr<const CanvasTexture> texture;
  ArtworkRepresentation representation;
  std::uint32_t participant{~0u};
  // camera_proxy only: the camera's artboard pixel of the plane's (x, y), 2x3 row-major (the physical
  // plane's own placement; solid::camera_proxy_plane). A lens camera's rays see its texels redistorted
  // through it, so the proxy shows the flat artwork as the canvas draws it (RayCamera::proxy_map).
  std::array<double, 6> film_from_plane{1,0,0, 0,1,0};
};
// A shadow catcher (PlaneIntent on a Null): camera rays pass through it; it receives
// the shadows and added light of the scene for the traced layer (film_path.hpp).
struct SolidCatcher {
  core::Uuid owner;
  core::SpatialMatrix placement; // Artboard spatial from the plane's local frame (centred, front -Z).
  core::PlaneIntent plane;       // Sampled at the frame's time.
  std::uint32_t participant{~0u};
  friend bool operator==(const SolidCatcher&, const SolidCatcher&) = default;
};
// An area light (AreaLightIntent on a Null): a one-sided emitter, invisible to camera
// rays, that lights, reflects and casts shadows.
struct SolidLight {
  core::Uuid owner;
  core::SpatialMatrix placement; // Artboard spatial from the light's local frame (centred, emitting +Z).
  core::AreaLightIntent light;   // Sampled at the frame's time.
  std::uint32_t participant{~0u};
  friend bool operator==(const SolidLight&, const SolidLight&) = default;
};
// Where the environment comes from (Layer3DIntent::environment). The worker decodes
// and caches it in the rendering space; `image` carries an Image source's file bytes.
struct SolidEnvironmentSource {
  core::EnvironmentSource kind{core::EnvironmentSource::none};
  std::shared_ptr<const core::ImageOriginal> image;
  std::string image_name; // Labels decode errors.
  friend bool operator==(const SolidEnvironmentSource&, const SolidEnvironmentSource&) = default;
};
// Render-worker policy from the traced layer's settings (Layer3DIntent).
struct SolidRenderSettings {
  unsigned sample_ceiling{1024};
  AdaptiveSampling sampling{.01f, 32};
  BounceLimits bounces;
  bool denoise{true};
  // Film pixels per micro-edge of displaced meshes (layer_3d.dicing_rate, SG-007).
  float dicing_rate{1};
  // The canvas's transient Preview Resolution (1, 2 or 4): a keyed film never traces
  // finer than its width and height divided by this. Never authored; final renders keep 1.
  unsigned minimum_divisor{1};
  friend bool operator==(const SolidRenderSettings&, const SolidRenderSettings&) = default;
};
// Canvas adoption state, shared immutably with the matching completed image.
struct SolidFrameCompletion {
  std::uint64_t generation{}, retirement{};
  core::Rect world; // Image bounds in canvas world coordinates.
  std::vector<core::SolidFrameOccurrence> occurrences;
  std::optional<core::Layer3DKey> layer;
  std::uint64_t session{}, program_revision{}, artwork_revision{}, prefix_revision{};
  std::optional<core::Layer3DRegionId> region;
  std::vector<core::Layer3DParticipantId> participants;
  std::optional<LayerRenderIdentity> identity{};
};
// Transient raster capture of one participant's colour and depth; never serialized or
// applied to authored state.
struct PrimaryRasterSample {
  std::uint32_t participant{}, sample{};
};
struct PrimaryRasterBatch {
  std::vector<PrimaryRasterSample> records;
  unsigned width{},height{};
};
struct SolidFrameInput {
  std::uint64_t generation{};  // Newer requests have larger generations.
  std::shared_ptr<const SolidFrameCompletion> completion; // Optional outside canvas presentation.
  std::shared_ptr<const PrimaryCompositionProgram> primary_program;
  std::shared_ptr<const PrimaryRegionInput> primary_region;
  std::shared_ptr<const PrimaryRasterBatch> raster_batch;
  // Transient raster request (particles-3d-gltf.md 4.1): `width` is twice the film width; the
  // left half is the shaded region, the right half the nearest surface's linear camera depth
  // as packed float bits (zero: no surface), for a 3D Particle System's depth merge.
  bool region_depth{};
  std::vector<SolidFrameObject> objects;
  // Object particles of the layer's 3D Particle Systems, immutable and shared with the canvas.
  std::vector<std::shared_ptr<const SolidInstanceBatch>> instance_batches;
  std::vector<SolidArtworkPlane> artwork;
  std::vector<SolidMaterialArtwork> material_artwork;
  // Chain texels the artwork textures may use: the canvas budget, or kOutputTexelBudget offline.
  std::size_t artwork_texel_budget{kCanvasTexelBudget};
  std::vector<SolidCatcher> catchers;
  core::CameraView camera;
  FilmMapping film;            // Film-normalized coordinates -> artboard pixels.
  // Retained raw lens for material Fields while Filament renders an ideal intermediate.
  std::optional<core::TrackingLens> material_field_lens{};
  unsigned width{}, height{};  // Film pixels.
  double artboard_width{}, artboard_height{};
  core::Color artboard_color{0,0,0,0}; // Zero alpha: a transparent artboard.
  std::vector<SolidLight> lights;
  SolidRenderSettings settings;
  core::RenderingSpace rendering_space{core::RenderingSpace::acescg};
  // The environment to decode on the worker (into `environment`); nullopt keeps
  // `environment` as given. Source None, and a source that cannot be resolved (a missing
  // or undecodable image: Scheduler::environment_error), light the scene with area lights only.
  std::optional<SolidEnvironmentSource> environment_source;
  // Image-based lighting in the rendering space; null uses a neutral grey sky only when
  // no environment source is given (renderer tests), else darkness.
  std::shared_ptr<const EnvironmentMap> environment;
  float environment_gain{1}, environment_rotation{}; // Rotation in radians about the page's up axis.
  PreviewDevice device{PreviewDevice::automatic};
  std::optional<std::array<unsigned char,16>> device_uuid; // The presenter's Vulkan device.
  double input_seconds{};      // monotonic_seconds() of the edit that produced it.
  std::optional<LayerRenderIdentity> identity{};
};
// Captures the exact request identity in its immutable completion, including film
// mapping and semantic region partition. Called before handing a request away.
void bind_frame_identity(SolidFrameInput&);
}
