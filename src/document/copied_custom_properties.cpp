#include "copied_custom_properties.hpp"
#include "vecto/core/custom_property.hpp"

namespace vecto::core {
void remap_copied_custom_properties(CustomProperties& record, const std::function<Uuid(const Uuid&)>& mapped,
                                  const std::unordered_map<std::string, Uuid>& copied) {
  const auto remap = [&](auto& ids) { for (auto& id : ids) id = mapped(id); };
  for (auto& property : record.properties) remap(property.media_targets);
  for (auto& preset : record.presets) {
    preset.id = make_uuid_v7();
    std::erase_if(preset.members, [&](const Uuid& id) { return !copied.contains(id.text()); });
    for (auto& id : preset.members) id = copied.at(id.text());
    for (auto& binding : preset.source_bindings)
      if (const auto found = copied.find(binding.second.text()); found != copied.end()) binding.second = found->second;
    for (auto& input : preset.inputs) {
      remap(input.objects);
      if (input.parent) input.parent = mapped(*input.parent);
      for (auto& attachments : input.attachments) {
        attachments.object = mapped(attachments.object);
        remap(attachments.children); remap(attachments.style_tags); remap(attachments.graphs);
      }
    }
  }
}
}
