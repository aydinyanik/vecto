#pragma once

#include "vecto/core/frame_occurrence.hpp"
#include "vecto/core/layer_3d_intent.hpp"
#include "vecto/core/spatial.hpp"

#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace vecto::core {
class Document;
struct EvaluatedScene;
struct Particle3DFrame;

inline constexpr std::size_t kLayer3DNoIndex = std::numeric_limits<std::size_t>::max();
inline constexpr std::string_view kLayer3DCheckpointDiagnostic =
    "3D participants must belong to an evaluated 3D Layer.";

struct Layer3DKey final {
  Uuid artboard, owner;
  SolidFrameOccurrence occurrence;
  friend bool operator==(const Layer3DKey&, const Layer3DKey&) = default;
};
// `particle_objects`: a 3D Particle System whose Object particles the path tracer renders as
// instances of its nested 3D objects (particles-3d.md 8.7); it owns no evaluated item.
enum class Layer3DParticipantKind : std::uint8_t { solid, artwork, catcher, area_light, gltf_mesh, particle_objects };
struct Layer3DKeyHash final {
  [[nodiscard]] std::size_t operator()(const Layer3DKey&) const noexcept;
};
struct Layer3DParticipantId final {
  Layer3DParticipantKind kind{Layer3DParticipantKind::artwork};
  Uuid intent_owner;
  SolidFrameOccurrence occurrence;
  friend bool operator==(const Layer3DParticipantId&, const Layer3DParticipantId&) = default;
};
struct Layer3DParticipant final {
  Layer3DParticipantId id;
  std::vector<std::size_t> items;  // Snapshot-local EvaluatedScene::items indices.
  SpatialMatrix artboard_from_local;
  std::optional<std::size_t> primary_region;  // Index in the owning layer's regions.
};
struct Layer3DParticipantIdHash final {
  [[nodiscard]] std::size_t operator()(const Layer3DParticipantId&) const noexcept;
};
struct Layer3DRegionId final {
  Layer3DKey layer;
  std::uint64_t program_revision{};
  std::size_t ordinal{};
  friend bool operator==(const Layer3DRegionId&, const Layer3DRegionId&) = default;
};
struct Layer3DReceiverPrefix final {
  // EvaluatedScene::paint_scopes index, or kLayer3DNoIndex for the body root.
  std::size_t accumulator_scope{kLayer3DNoIndex};
  std::size_t command_end{};  // Exclusive body prefix, at its replace_region command.
  std::uint64_t revision{};
};
enum class Layer3DRegionKind : std::uint8_t { planar, spatial };
struct Layer3DPaintScopeId final {
  Uuid owner;
  SolidFrameOccurrence occurrence;
  bool filter_layer{};
  friend bool operator==(const Layer3DPaintScopeId&, const Layer3DPaintScopeId&) = default;
};
// Semantic camera partition, independent of region ordinals and array remaps.
struct Layer3DRegionKey final {
  Layer3DRegionKind kind{Layer3DRegionKind::planar};
  std::vector<Layer3DParticipantId> participants;
  std::vector<Layer3DPaintScopeId> scopes;
  friend bool operator==(const Layer3DRegionKey&, const Layer3DRegionKey&) = default;
};
struct Layer3DRegionKeyHash final {
  [[nodiscard]] std::size_t operator()(const Layer3DRegionKey&) const noexcept;
};
struct Layer3DRegion final {
  Layer3DRegionId id;
  Layer3DRegionKind kind{Layer3DRegionKind::planar};
  std::vector<std::size_t> primary_participants;
  std::vector<std::size_t> original_items;  // Original painter order, never sorted by remapping.
  Layer3DReceiverPrefix receiver_prefix;
  Rect source_bounds;  // Source/output workspace coordinates, like DrawItem bounds.
  Layer3DRegionKey key{};
};
enum class Layer3DPaintOperation : std::uint8_t { enter_scope, leave_scope, draw_item, replace_region, draw_layer, draw_particles };
struct Layer3DPaintCommand final {
  Layer3DPaintOperation operation{Layer3DPaintOperation::draw_item};
  // Scope/item in EvaluatedScene, region in the owning layer, or layer in Layer3DScene.
  std::size_t index{};
  // Paired event index in this program; kLayer3DNoIndex for non-scope commands.
  std::size_t matching{kLayer3DNoIndex};
  std::shared_ptr<const Particle3DFrame> particles{};
};
struct Layer3DRevisions final {
  std::uint64_t membership{}, geometry{}, transport{}, artwork{}, composition{}, sampling{}, post_appearance{};
  std::uint64_t primary_routing{};
  std::uint64_t body_appearance{};
};
struct Layer3DScope final {
  Layer3DKey key;
  std::optional<Layer3DKey> parent_layer;
  std::size_t boundary_scope{kLayer3DNoIndex};  // Mandatory, even for a zero-item body.
  Layer3DIntent settings;
  Layer3DRevisions revisions;
  std::vector<Layer3DParticipant> participants;
  std::vector<Layer3DRegion> regions;
  std::vector<Layer3DPaintCommand> body_program;
  Rect source_bounds;
  // Unknown means the enclosing output extent, never an empty rectangle.
  std::optional<Rect> projected_output_bounds;
  // The artboard's output camera as this frame evaluated it, graph writes included (a Solved Camera's
  // pose, focal length and lens), so the layer is traced through the camera its artboard's 3-D cards
  // are drawn through (TRACK-004 WRAP-B). The frame's sampled document restores graph inputs for the
  // inspector and cannot supply it. None without an output camera.
  std::optional<CameraView> camera;
};
struct Layer3DSupportReport final {
  std::uint64_t document_generation{};
  std::size_t authored_layer_count{};
  bool multiple{}, nested{}, instanced{}, unowned_participants{};
  std::vector<Uuid> offending_owners;
  [[nodiscard]] bool supported() const noexcept {
    return !unowned_participants;
  }
  friend bool operator==(const Layer3DSupportReport&, const Layer3DSupportReport&) = default;
};
struct Layer3DScene final {
  std::vector<Layer3DScope> layers;
  std::vector<Layer3DPaintCommand> outer_program;
  Layer3DSupportReport support;
};
struct Layer3DSceneRemap final {
  // Complete old-to-new maps. nullopt removes an entry; duplicate destinations are invalid.
  std::vector<std::optional<std::size_t>> items, paint_scopes;
  std::vector<Uuid> retained_artboards;  // Empty retains none.
  // Set when workspace/output coordinates change. Artboard-local placements stay unchanged.
  std::optional<AffineTransform> output_from_source;
};

[[nodiscard]] Layer3DSupportReport inspect_layer_3d_support(const Document&);
// Borrows a scope from scene; invalidated by mutation/destruction of scene.
[[nodiscard]] const Layer3DScope* find_layer_3d(const Layer3DScene&, const Layer3DKey&) noexcept;
[[nodiscard]] const Layer3DSupportReport& layer_3d_support(const Layer3DScene&) noexcept;
// Validate published ownership, semantic identities and ordered paint references.
[[nodiscard]] bool validate_layer_3d_scene(const EvaluatedScene&, std::string* error = nullptr);
// Invalid maps, removed required boundaries/prefix accumulators, or inconsistent appends throw.
[[nodiscard]] std::shared_ptr<const Layer3DScene> remap_layer_3d_scene(const Layer3DScene&, const Layer3DSceneRemap&);
void append_layer_3d_scene(Layer3DScene& destination, const Layer3DScene& source,
                           std::size_t item_offset, std::size_t paint_scope_offset);
}  // namespace vecto::core
