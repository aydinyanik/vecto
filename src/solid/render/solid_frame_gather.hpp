#pragma once
// Canvas side of the path tracer: a pointer scan of one published frame (the evaluated
// scene and the sampled document it came from). Paths stay the evaluator's shared
// immutable output; text layout clips use cached disposable solid-source paths.
#include "solid_frame_input.hpp"
#include "primary_composition.hpp"
#include "vecto/core/document_value_types.hpp"
#include "vecto/core/layer_3d_scene.hpp"
#include <cstddef>
#include <optional>
#include <span>
#include <unordered_map>
#include <utility>
#include <vector>

namespace vecto::core {
class Document;
struct DrawItem;
struct EvaluatedScene;
class SolidSourceCache;
}

namespace vecto::solid {
[[nodiscard]] bool document_has_solids(const core::Document&) noexcept;
// Layer bodies participate even when they need composition without ray samples.
[[nodiscard]] bool document_traces(const core::Document&) noexcept;

// A flat, untraced card traced as one textured plane: every listed item shares the
// owner's spatial placement.
struct GatheredCard {
  core::Uuid owner;
  core::SpatialMatrix placement; // Artboard spatial from the card's [0,w]x[0,h], origin at bounds.
  core::Rect bounds;             // Flat workspace bounds of its items.
  std::vector<std::size_t> items;
};
struct SolidGather {
  core::Uuid artboard;
  std::optional<core::Layer3DKey> layer;
  std::vector<core::Layer3DParticipant> participants;
  std::vector<std::size_t> object_participants, card_participants, catcher_participants;
  std::vector<PrimaryParticipant> primary_participants;
  core::BlendModeSpace blend_space{core::BlendModeSpace::perceptual};
  std::vector<SolidFrameObject> objects;
  // 3D Particle Systems whose Object particles the path tracer renders (particles-3d.md 8.7),
  // each with its participant index. Their instances come from the particle renderer
  // (SolidFrameInput::instance_batches), not from this gather.
  std::vector<std::pair<core::Uuid, std::uint32_t>> particle_systems;
  std::vector<std::size_t> object_items;     // Exact evaluated fill item per object, in objects order.
  std::vector<core::Rect> object_bounds;    // Path-local bounds per object.
  std::vector<core::Uuid> owners;           // Traced solids' owners, unique, sorted by text.
  std::vector<std::size_t> solid_items;     // Every item of a traced object (its 2.5D card).
  std::vector<core::Uuid> solid_item_owners; // The solid owner of each solid_items entry.
  std::vector<std::size_t> artwork_items;   // The artboard's non-3D artwork (the z=0 plane).
  std::vector<GatheredCard> cards;          // Other spatial cards, in draw order.
  std::vector<SolidCatcher> catchers;       // The board's active (visible, enabled) shadow catchers.
  std::vector<SolidLight> lights;           // The board's active area lights.
  // The layer's path tracer settings (sampled), as the worker applies them.
  SolidRenderSettings settings;
  core::RenderingSpace rendering_space{core::RenderingSpace::acescg};
  SolidEnvironmentSource environment;
  float environment_gain{1}, environment_rotation{}; // 2^exposure; radians about the page's up axis.
  std::shared_ptr<const PrimaryCompositionProgram> program{};
};
// A request carrying the gathered scene content and lighting: objects, catchers,
// lights, settings, rendering space and environment. The caller adds the camera, film,
// artwork planes, artboard and device.
[[nodiscard]] SolidFrameInput gathered_input(const SolidGather&);
// The worker policy of a layer's sampled settings: rounded sample counts and bounces.
[[nodiscard]] SolidRenderSettings solid_render_settings(const core::Layer3DIntent&) noexcept;
// Membership and placement come exclusively from this frozen publication. Intent
// values are read from its sampled document by the published role owner.
[[nodiscard]] SolidGather gather_layer_3d(const core::EvaluatedScene&, const core::Document& sampled,
    const core::Layer3DScope&, core::SolidSourceCache* sources = nullptr);
using SolidGatherCollection = std::unordered_map<core::Layer3DKey, SolidGather, core::Layer3DKeyHash>;
// One prepared publication/scope lookup, one visit per requested participant.
// Empty keys requests every published layer; duplicate/missing keys are rejected.
[[nodiscard]] SolidGatherCollection gather_layers_3d(const core::EvaluatedScene&, const core::Document& sampled,
    std::span<const core::Layer3DKey> keys = {}, core::SolidSourceCache* sources = nullptr);
// Ordinary 2D artwork is camera-independent on the canvas (cameras-and-3d-cards.md):
// it always fills the artboard. Its camera-only receiver proxy is a backdrop: the
// camera-facing plane that `view` projects exactly onto the artboard's
// [0,width]x[0,height], at the view depth of the artboard centre (the artboard plane
// in the front view), moved back at least 1 px behind every gathered solid box and
// catcher, so solids stand in front of it and catchers always shadow it. Nullopt when
// that depth lies behind a perspective camera. Physical artwork remains at z=0
// independently of this proxy and its availability.
[[nodiscard]] std::optional<core::SpatialMatrix> camera_receiver_plane_placement(const core::CameraView&, double width,
    double height, const SolidGather& gather);
// The camera-only receiver proxy of a physical artwork plane (artboard-local z = 0) at `proxy`
// (camera_receiver_plane_placement): the same texture, and the plane's artboard pixels for a lens
// camera's redistortion of its texels (SolidArtworkPlane::film_from_plane).
[[nodiscard]] SolidArtworkPlane camera_proxy_plane(const SolidArtworkPlane& physical, const core::SpatialMatrix& proxy);
// Artboard pixels covered by solids' conservative boxes, spatial cards and catchers'
// planes (where shadows can fall), including lens blur and a lens camera's distortion (its
// distorted region: ray_camera.hpp); nullopt when a corner cannot be projected (behind the camera).
[[nodiscard]] std::optional<core::Rect> projected_solid_bounds(const SolidGather&, const core::CameraView& view);
// A copy of `scene` with only the items `keep` marks. Paint scopes, spatial runs and
// dirty indices are remapped and the copy gets a new paint identity. With
// `keep_damage` (the previous copy removed the same items) the scene's dirty region
// still describes the change; otherwise the copy redraws fully.
[[nodiscard]] core::EvaluatedScene filter_scene_items(const core::EvaluatedScene&, const std::vector<bool>& keep,
    bool keep_damage = false);
}
