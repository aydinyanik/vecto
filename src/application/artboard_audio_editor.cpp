#include "vecto/core/artboard_commands.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/authored_property.hpp"

namespace vecto::core {
ActionResult ArtboardCommands::edit_audio_output(const std::vector<AnimationPropertyAddress>& addresses,
    const AnimationValue& value, bool streaming) {
  if (addresses.empty()) return {false, "No artboard audio parameter selected"};
  auto candidate = editor_.session_.document;
  for (const auto& address : addresses) {
    const auto binding = bind_authored_property(address.property);
    if (!artboard_audio_default(address.property) || !binding.property ||
        !animation_component_editable(candidate, address)) return {false, "Artboard audio parameter is unavailable or locked"};
    const auto* track = candidate.find_base_animation_track(address.owner, address.property);
    if (track ? track->enabled : editor_.timeline_.auto_key) {
      if (!candidate.upsert_animation_key(address.owner, address.property, editor_.timeline_.current_frame,
          value, editor_.timeline_.default_interpolation)) return {false, "Invalid artboard audio key"};
    } else if (!binding.property->accepts(value) || !binding.property->write(binding, candidate, address.owner, value))
      return {false, "Invalid artboard audio parameter"};
  }
  if (candidate == editor_.session_.document) return {true, {}};
  if (!candidate.finite()) return {false, "Invalid artboard audio edit"};
  const auto before = editor_.snapshot();
  editor_.session_.document = std::move(candidate);
  editor_.evaluate();
  if (!streaming && !editor_.session_.transaction) editor_.push_history("Edit Artboard Audio Output", before);
  return {true, {}};
}
} // namespace vecto::core
