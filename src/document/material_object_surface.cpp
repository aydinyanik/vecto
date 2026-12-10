#include "vecto/core/material_object_surface.hpp"

#include "vecto/core/document.hpp"
#include "vecto/core/document_intents.hpp"
#include "vecto/core/graph_image_outputs.hpp"
#include "vecto/core/material_object.hpp"
#include "vecto/core/node_graph.hpp"

#include <algorithm>

namespace vecto::core {

bool material_link_target(const Document& document, const Uuid& id) noexcept {
  return document.surface_materials.find(id) != nullptr;
}

std::string material_channel_key(const Uuid& material, std::string_view channel, std::string_view secondary) {
  // Channel names are escaped: '#' separates the parts, and renderer caches split their keys
  // at ':'.
  const auto escaped = [](std::string_view name) {
    std::string result;
    for (const char c : name) {
      if (c == '%') result += "%25";
      else if (c == '#') result += "%23";
      else if (c == ':') result += "%3A";
      else result += c;
    }
    return result;
  };
  auto key = material.text() + "#" + escaped(channel);
  if (!secondary.empty()) key += "#" + escaped(secondary);
  return key;
}

std::string material_viewer_key(const Uuid& material, const Uuid& viewer_tag) {
  // Escaped channel names hold no '#', so no channel key equals this one.
  return material.text() + "##viewer#" + viewer_tag.text();
}

void append_material_channel_requests(std::vector<MaterialChannelRequest>& requests,
                                      std::span<const ShaderTextureBinding> textures) {
  for (const auto& texture : textures) {
    const auto& binding = texture.binding;
    if (binding.material_object.empty() || binding.artboard.empty()) continue;
    if (std::ranges::find(requests, binding.artboard, &MaterialChannelRequest::key) != requests.end()) continue;
    requests.push_back({binding.artboard, binding.material_object, binding.material_channel, {}, false});
  }
}

}  // namespace vecto::core
