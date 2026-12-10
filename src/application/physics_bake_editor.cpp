#include "vecto/core/editor_core.hpp"
#include "vecto/core/physics_commands.hpp"
#include "vecto/core/physics_bake.hpp"

namespace vecto::core {
ActionResult PhysicsCommands::commit_physics_bake(PhysicsBakeResult&& result) {
  if (editor_.session_.transaction || editor_.session_.text_edit) return {false, "Finish the active edit before baking"};
  if (result.cancelled || !result.error.empty() || !result.source || !result.candidate)
    return {false, result.error.empty() ? "Bake cancelled or incomplete" : result.error};
  if (auto refusal = selected_layer_base_write_refusal(editor_.session_.document); !refusal.empty())
    return {false, std::move(refusal)};
  if (base_rewrites_layered_channel(editor_.session_.document, *result.candidate))
    return {false, "A layer keys a channel this bake writes. Delete the layer keys or the layer before baking."};
  if (editor_.session_.document.id() != result.source->id() ||
      editor_.session_.document.mutation_revision() != result.source->mutation_revision() ||
      !(editor_.session_.document == *result.source))
    return {false, "The document changed during preparation; prepare the bake again"};
  auto before = editor_.snapshot();
  editor_.timeline_.playing = false;
  editor_.session_.document = std::move(*result.candidate);
  result.candidate.reset();
  editor_.push_history("Bake Physics to Transform Keys", std::move(before));
  editor_.evaluate();
  return {true, "Baked motion; source preserved. Unbake restores live physics at any time"};
}
ActionResult PhysicsCommands::unbake_physics() {
  if (editor_.session_.transaction || editor_.session_.text_edit) return {false,"Finish the active edit before unbaking"};
  auto candidate=editor_.session_.document;
  if (!candidate.physics.unbake_physics(editor_.session_.selection.ordered)) return {false,"No unlocked baked objects selected"};
  auto before=editor_.snapshot(); editor_.timeline_.playing=false; editor_.session_.document=std::move(candidate);
  editor_.push_history("Unbake Physics",std::move(before)); editor_.evaluate();
  return {true,"Original transform animation restored; live physics uses your current settings"};
}
} // namespace vecto::core
