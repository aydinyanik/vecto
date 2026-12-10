#pragma once
// Rebind (DrawingLayerCommands::rebind_rig) on any candidate document.
#include "vecto/core/document_value_types.hpp"

#include <string>
#include <vector>

namespace vecto::core {
class Document;
class RectangleEvaluator;

// Recaptures `bindings` on `candidate` at the pose `shown` displays at `current_frame`:
// Weighted bindings keep their painted weights and masks, and each Bone its influence;
// Mesh bindings capture their artwork again, images with the pixels `live` decoded.
// Returns why one could not be captured, or empty.
[[nodiscard]] std::string recapture_rig_bindings(Document& candidate, const Document& shown, const RectangleEvaluator& live,
                                                 double current_frame, const std::vector<Uuid>& bindings);

// Makes `binding` follow `bones`, captured at the pose `shown` displays (see
// DrawingLayerCommands::set_rig_binding_bones). Returns why it could not, or empty.
[[nodiscard]] std::string set_rig_binding_bones_on(Document& candidate, const Document& shown,
                                                   const RectangleEvaluator& live, double current_frame,
                                                   const Uuid& binding, std::vector<Uuid> bones);

// The Rig Bindings the selection names: selected bindings, else those under selected artwork.
[[nodiscard]] std::vector<Uuid> selected_rig_bindings(const Document&, const std::vector<Uuid>& selection);

}  // namespace vecto::core
