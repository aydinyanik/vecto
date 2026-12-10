#include "vecto/core/published_frame.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/corner_pin.hpp"
#include "vecto/core/physics_evaluation.hpp"

#include <algorithm>

namespace vecto::core {

// The adopted frame: the UI thread reads it while the evaluation thread may be evaluating the next.
const EvaluatedScene& PublishedFrame::scene() const noexcept { return editor_.evaluation_.frame().scene; }
std::vector<const DrawItem*> PublishedFrame::hit_order(Point world) const {
  return core::hit_order(editor_.evaluation_.frame().scene, world);
}
std::optional<Point> PublishedFrame::hit_test(const DrawItem& item, Point world, double view_tolerance) const noexcept {
  const auto& frame = editor_.evaluation_.frame();
  return core::pick_scene_item(frame.scene, frame.corner_pins, item, world, view_tolerance);
}
bool PublishedFrame::hits(const DrawItem& item, Point world, double view_tolerance) const noexcept {
  const auto& frame = editor_.evaluation_.frame();
  return core::hit_scene_item(frame.scene, frame.corner_pins, item, world, view_tolerance);
}
std::optional<Point> PublishedFrame::unpin(const DrawItem& item, Point world) const noexcept {
  const auto& frame = editor_.evaluation_.frame();
  return core::unpin_scene_point(frame.scene, frame.corner_pins, item, world);
}
CornerPinChain PublishedFrame::pins_of(const DrawItem& item) const {
  const auto& frame = editor_.evaluation_.frame();
  return core::corner_pin_chain(frame.scene, frame.corner_pins, item);
}
CornerPinChain PublishedFrame::pins_of(const Uuid& owner) const {
  const auto& items = editor_.evaluation_.frame().scene.items;
  const auto found = std::ranges::find(items, owner, &DrawItem::owner);
  return found == items.end() ? CornerPinChain{} : pins_of(*found);
}
const EvaluationMetrics& PublishedFrame::metrics() const noexcept { return editor_.evaluation_.frame().totals; }
EvaluationQuality PublishedFrame::quality() const noexcept { return editor_.evaluation_.frame().quality; }
const EditorCameraView* PublishedFrame::editor_camera() const noexcept {
  return editor_.evaluation_.frame().camera.get();
}
const Document* PublishedFrame::sampled_document() const noexcept {
  const auto& sampled = editor_.evaluation_.frame().sampled;
  return sampled ? &*sampled : nullptr;
}
const std::vector<RigChainResult>& PublishedFrame::rig_chains() const noexcept {
  return editor_.evaluation_.frame().rig_chains;
}
const std::vector<ConstraintTagState>& PublishedFrame::constraint_tags() const noexcept {
  return editor_.evaluation_.frame().constraint_tags;
}
bool PublishedFrame::physics_pending() const noexcept { return editor_.evaluation_.frame().physics_pending; }
bool PublishedFrame::optical_flow_pending() const noexcept { return editor_.evaluation_.frame().optical_flow_pending; }
const std::string& PublishedFrame::rendered_state() const noexcept { return editor_.evaluation_.frame().rendered_state; }
const std::vector<PhysicsDefinition>& PublishedFrame::physics_definitions() const {
  static const std::vector<PhysicsDefinition> none;
  const auto& definitions = editor_.evaluation_.frame().physics_definitions;
  return definitions ? *definitions : none;
}
const std::vector<PhysicsMeshPreview>& PublishedFrame::physics_meshes() const noexcept {
  return editor_.evaluation_.frame().physics_meshes;
}
const std::vector<PhysicsMotorState>& PublishedFrame::physics_motors() const noexcept {
  return editor_.evaluation_.frame().physics_motors;
}
const std::vector<PhysicsConstraintState>& PublishedFrame::physics_constraints() const noexcept {
  return editor_.evaluation_.frame().physics_constraints;
}
std::optional<AffineTransform> PublishedFrame::physics_clone_pose(const Uuid& id) const {
  const auto& poses = editor_.evaluation_.frame().physics_clone_poses;
  const auto found = poses.find(id.text());
  return found == poses.end() ? std::nullopt : std::optional{found->second};
}
std::optional<double> PublishedFrame::physics_mass(const Uuid& owner) const {
  const auto& masses = editor_.evaluation_.frame().physics_masses;
  const auto found = masses.find(owner);
  return found == masses.end() ? std::nullopt : std::optional{found->second};
}
// Decoded media reads without waiting (see EvaluationSession::image_pixels).
std::shared_ptr<const ImagePixels> PublishedFrame::image_pixels(const ImageIntent& image) const {
  return editor_.evaluation_.image_pixels(image);
}
ImagePixelResolver PublishedFrame::image_resolver() const { return editor_.evaluation_.image_resolver(); }
std::shared_ptr<const SoundAudioData> PublishedFrame::sound_audio(const SoundAudioSource& source) const {
  return editor_.evaluation_.sound_audio(source);
}
SoundAudioResolver PublishedFrame::sound_audio_resolver() const { return editor_.evaluation_.sound_audio_resolver(); }
// Fonts and drawing captures read the evaluator's caches: they wait for an idle evaluator.
std::shared_ptr<const ImagePixels> PublishedFrame::drawing_field_pixels(
    const Document& document, const Uuid& layer, double frame, Rect& bounds) const {
  return editor_.evaluation_.evaluator().drawing_field_pixels(document, layer, frame, bounds);
}
std::shared_ptr<const EvaluatedScene> PublishedFrame::rendered_field_source(
    const Document& document, const RenderedSourceRequest& request, std::string& error) const {
  return editor_.evaluation_.evaluator().rendered_field_source(document, request, error);
}
TextFontResources PublishedFrame::accepted_text_fonts(const Uuid& text) const {
  return editor_.evaluation_.evaluator().accepted_text_fonts(text);
}

}  // namespace vecto::core
