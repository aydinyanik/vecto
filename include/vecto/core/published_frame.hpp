#pragma once
// Published frame: read-only queries on the latest evaluated frame for UI code — the scene and its
// hit order, evaluation metrics and quality, the editor camera and sampled document it used, rig and
// physics previews, and the media and fonts it resolved. UI code reads these instead of the evaluator.
#include "vecto/core/corner_pin.hpp"
#include "vecto/core/evaluator.hpp"

#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace vecto::core {

class EditorCore;

// Owned by Editor as `frame`; borrows the owning Editor, which outlives it.
class PublishedFrame final {
 public:
  explicit PublishedFrame(EditorCore& editor) noexcept : editor_(editor) {}
  PublishedFrame(const PublishedFrame&) = delete;
  PublishedFrame& operator=(const PublishedFrame&) = delete;
  [[nodiscard]] const EvaluatedScene& scene() const noexcept;
  // Topmost-first pick candidates at a workspace point (see core::hit_order).
  [[nodiscard]] std::vector<const DrawItem*> hit_order(Point world) const;
  // Pin-aware pick of a hit_order candidate (core::pick_scene_item with the frame's precomputed FX-group
  // pins): on a hit, `world` with every Corner Pin of the item undone, which code mapping the click into
  // the item's geometry uses instead of `world`; none on a miss. An item that is not of this frame's
  // scene (nested scenes, 3-D Layer snapshots, particle templates) is tested through its own pins only.
  [[nodiscard]] std::optional<Point> hit_test(const DrawItem& item, Point world, double view_tolerance) const noexcept;
  // hit_test's yes/no for code that only needs the item (selection, hover, reference picking).
  [[nodiscard]] bool hits(const DrawItem& item, Point world, double view_tolerance) const noexcept;
  // Any canvas point through the same pins, beyond the pinned area too (core::unpin_scene_point).
  [[nodiscard]] std::optional<Point> unpin(const DrawItem& item, Point world) const noexcept;
  // Those pins captured for a drag that continues a pick (core::corner_pin_chain); `owner`: its first
  // drawn item (empty when nothing of it is drawn).
  [[nodiscard]] CornerPinChain pins_of(const DrawItem& item) const;
  [[nodiscard]] CornerPinChain pins_of(const Uuid& owner) const;
  [[nodiscard]] const EvaluationMetrics& metrics() const noexcept;
  [[nodiscard]] EvaluationQuality quality() const noexcept;
  [[nodiscard]] const EditorCameraView* editor_camera() const noexcept;
  // Read-only sampled intent for inspector/handle display; never an authoring target.
  [[nodiscard]] const Document* sampled_document() const noexcept;
  [[nodiscard]] const std::vector<RigChainResult>& rig_chains() const noexcept;
  // Solved constraint tags of the published frame (problems, effective Strength, links).
  [[nodiscard]] const std::vector<ConstraintTagState>& constraint_tags() const noexcept;
  [[nodiscard]] bool physics_pending() const noexcept;
  [[nodiscard]] bool optical_flow_pending() const noexcept;
  // What the frame renders, apart from its view and quality (FrameSnapshot::rendered_state);
  // empty when unknown.
  [[nodiscard]] const std::string& rendered_state() const noexcept;
  [[nodiscard]] const std::vector<PhysicsDefinition>& physics_definitions() const;
  [[nodiscard]] const std::vector<PhysicsMeshPreview>& physics_meshes() const noexcept;
  [[nodiscard]] const std::vector<PhysicsMotorState>& physics_motors() const noexcept;
  [[nodiscard]] const std::vector<PhysicsConstraintState>& physics_constraints() const noexcept;
  [[nodiscard]] std::optional<AffineTransform> physics_clone_pose(const Uuid& id) const;
  [[nodiscard]] std::optional<double> physics_mass(const Uuid& owner) const;
  [[nodiscard]] std::shared_ptr<const ImagePixels> image_pixels(const ImageIntent& image) const;
  [[nodiscard]] ImagePixelResolver image_resolver() const;
  [[nodiscard]] std::shared_ptr<const SoundAudioData> sound_audio(const SoundAudioSource& source) const;
  [[nodiscard]] SoundAudioResolver sound_audio_resolver() const;
  // Immutable Drawing Layer appearance for Image Fields and viewport previews.
  [[nodiscard]] std::shared_ptr<const ImagePixels> drawing_field_pixels(
      const Document& document, const Uuid& layer, double frame, Rect& bounds) const;
  // A Growth Field source as it renders, for a viewport preview outside the evaluation walk.
  [[nodiscard]] std::shared_ptr<const EvaluatedScene> rendered_field_source(
      const Document& document, const RenderedSourceRequest& request, std::string& error) const;
  // Accepted font bytes the text was shaped with.
  [[nodiscard]] TextFontResources accepted_text_fonts(const Uuid& text) const;

 private:
  EditorCore& editor_;
};

}  // namespace vecto::core
