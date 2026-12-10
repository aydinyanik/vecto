#pragma once

#include "vecto/core/layer_3d_scene.hpp"
#include <unordered_map>

namespace vecto::core {
// One evaluation's typed layer contexts. All indices address its final scene;
// no document or renderer cache is retained by the immutable publication.
class Layer3DPublicationBuilder final {
 public:
  void enter_layer(Layer3DScope);
  void append_participant(Layer3DParticipant);
  void append_paint_event(Layer3DPaintCommand);
  void leave_layer();
  std::shared_ptr<const Layer3DScene> finish(const EvaluatedScene&, const Layer3DSupportReport&);
 private:
  Layer3DScene scene_;
  std::vector<std::size_t> stack_;
  std::vector<std::unordered_map<Layer3DParticipantId, std::size_t, Layer3DParticipantIdHash>> participant_indices_;
};

// Called on the sampled display list before camera projection. Authored support
// is supplied separately, before sampling or artboard/visibility reductions.
void publish_layer_3d_scene(const Document& sampled, EvaluatedScene&,
    const Layer3DSupportReport&, const EvaluatedScene* previous = nullptr);
void prepare_layer_3d_scopes(const Document&, EvaluatedScene&);

// Retains a board's explicit events and remaps every item/scope reference.
void retain_layer_3d_artboard(EvaluatedScene&, const Document&, const Uuid&);
}  // namespace vecto::core
