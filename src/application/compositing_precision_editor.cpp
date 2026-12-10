// Compositing precision commands: the document target and per-object overrides
// (vecto/core/compositing_precision.hpp).
#include "vecto/core/editor_core.hpp"
#include "vecto/core/color_commands.hpp"

#include <algorithm>

namespace vecto::core {

ActionResult ColorCommands::set_compositing_precision(CompositingPrecision value) {
  if (!parse_compositing_precision(compositing_precision_name(value)))
    return ActionResult{false, "unsupported compositing precision"};
  if (editor_.session_.document.color.compositing_precision() == value) return {true, {}};
  return editor_.structural_action("Compositing Precision", [&] {
    return editor_.session_.document.color.set_compositing_precision(value);
  });
}

ActionResult ColorCommands::set_object_precision(const std::vector<Uuid>& ids,
                                                 std::optional<CompositingPrecision> value) {
  if (ids.empty()) return ActionResult{false, "Select the objects to set precision on"};
  const auto& document = editor_.session_.document;
  if (std::ranges::all_of(ids, [&](const Uuid& id) {
        const auto* object = document.object_of(id);
        return object && object->precision == value;
      })) return {true, {}};
  return editor_.structural_action("Set Precision", [&] {
    return editor_.session_.document.set_object_precision(ids, value);
  });
}

}  // namespace vecto::core
