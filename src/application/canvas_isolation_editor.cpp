#include "vecto/core/editor_core.hpp"
#include "vecto/core/evaluation_commands.hpp"
#include "vecto/core/material_object.hpp"

namespace vecto::core {
ActionResult EvaluationCommands::set_fx_stage_preview(std::vector<FxStagePreviewSource> sources) {
  if (sources.size() > 2) return {false, "Preview accepts at most two FX stages"};
  for (const auto& source : sources)
    if (!valid_fx_branch_source(editor_.session_.document, source.stage))
      return {false, "The FX preview stage is no longer available"};
  if (editor_.evaluation_.set_fx_stage_preview(std::move(sources))) editor_.evaluate();
  return {true, {}};
}

ActionResult EvaluationCommands::set_material_channel_preview(std::vector<MaterialChannelRequest> requests) {
  for (const auto& request : requests)
    if (!is_material(editor_.session_.document, request.material)) return {false, "The Material is no longer available"};
  if (editor_.evaluation_.set_material_channel_preview(std::move(requests))) editor_.evaluate();
  return {true, {}};
}

ActionResult EvaluationCommands::set_graph_channel(const Uuid& object, GraphChannelView view) {
  if (!editor_.session_.document.object_of(object)) return {false, "The object is no longer available"};
  if (editor_.evaluation_.set_graph_channel_view(object, std::move(view))) editor_.evaluate();
  return {true, {}};
}

GraphChannelView EvaluationCommands::graph_channel(const Uuid& object) const {
  const auto& views = editor_.evaluation_.settings().graph_channel_views;
  const auto found = views.find(object);
  return found == views.end() ? GraphChannelView{} : found->second;
}

const CanvasIsolation& EvaluationCommands::canvas_isolation() const noexcept {
  return editor_.evaluation_.settings().canvas_isolation;
}

ActionResult EvaluationCommands::toggle_canvas_isolation(CanvasIsolationMode mode) {
  if (editor_.session_.transaction || editor_.session_.text_edit)
    return {false, "Finish the current edit before changing canvas isolation"};
  auto isolation = canvas_isolation();
  if (mode == isolation.mode || mode == CanvasIsolationMode::off) {
    isolation = {};
  } else {
    if (!isolation.active()) {
      for (const auto& id : editor_.session_.selection.ordered)
        if (editor_.session_.document.object_of(id)) isolation.roots.push_back(id);
      if (isolation.roots.empty()) return {false, "Select an object to isolate"};
    }
    isolation.mode = mode;
  }
  if (editor_.evaluation_.set_canvas_isolation(std::move(isolation))) editor_.evaluate();
  return {true, {}};
}
}  // namespace vecto::core
