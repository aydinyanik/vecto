#include "vecto/core/editor_core.hpp"
#include "vecto/core/hierarchy_commands.hpp"

#include <algorithm>
#include <utility>

namespace vecto::core {
namespace {
ActionResult success() { return {true, {}}; }
ActionResult failure(std::string message) { return {false, std::move(message)}; }

bool compositing_matches(const Document& document,
                         const std::vector<Uuid>& objects,
                         std::optional<double> opacity,
                         std::optional<BlendMode> blend_mode) {
  return !objects.empty() && std::ranges::all_of(objects, [&](const Uuid& id) {
    const auto* object = document.object_of(id);
    return object && (!opacity || object->opacity == *opacity) &&
        (!blend_mode || object->blend_mode == *blend_mode);
  });
}
}  // namespace

ActionResult HierarchyCommands::set_object_compositing(
    const std::vector<Uuid>& objects, std::optional<double> opacity,
    std::optional<BlendMode> blend_mode, std::string label) {
  if (!editor_.session_.document_open) return failure("cannot edit a closed document");
  if (objects.empty()) return failure("object compositing needs a selection");
  if (editor_.session_.transaction) {
    if (!editor_.session_.document.set_object_compositing(objects, opacity, blend_mode)) {
      if (compositing_matches(editor_.session_.document, objects, opacity, blend_mode))
        return success();
      return failure("object compositing edit was rejected atomically");
    }
    editor_.evaluation_.set_quality(EvaluationQuality::interactive);
    editor_.evaluate();
    return success();
  }
  const auto before = editor_.snapshot();
  if (!editor_.session_.document.set_object_compositing(objects, opacity, blend_mode)) {
    if (compositing_matches(editor_.session_.document, objects, opacity, blend_mode))
      return success();
    return failure("object compositing edit was rejected atomically");
  }
  editor_.evaluation_.set_quality(EvaluationQuality::preview);
  editor_.evaluate();
  editor_.push_history(std::move(label), before);
  return success();
}

}  // namespace vecto::core
