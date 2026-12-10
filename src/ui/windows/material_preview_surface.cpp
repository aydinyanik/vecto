#include "material_preview_surface.hpp"

#include "../../evaluation/shader_graph_resolve.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/graph_shader.hpp"
#include "vecto/core/material_object.hpp"
#include "vecto/core/material_object_surface.hpp"
#include "vecto/core/node_graph.hpp"
#include "vecto/core/surface_material_graphs.hpp"

#include <algorithm>

namespace vecto::ui::windows {

namespace {

// The name of `material`'s Main output (its Base Color), which its captures use for Main.
std::string main_output(const core::Document& document, const core::Uuid& material) {
  const auto outputs = core::object_image_outputs(document, material);
  const auto found = std::ranges::find_if(outputs, [](const auto& output) { return output.main; });
  return found == outputs.end() ? std::string(core::kMaterialBaseColorChannel) : found->name;
}

// One output of `material` shown unlit: a Canvas Texture reading `channel` into Base Color.
core::NodeGraphTag display_graph(const core::Uuid& material, const std::string& channel) {
  auto graph = core::new_material_graph();
  auto& output = graph.nodes.front();
  (void)core::set_graph_shader_value(output, core::kShaderUnlit, true);
  (void)core::set_graph_shader_value(output, core::kShaderDoubleSided, true);
  core::PropertyGraphNode texture;
  texture.id = core::make_uuid_v7();
  (void)core::configure_graph_shader(texture, "shader_canvas_texture");
  texture.texture_source.kind = core::GraphTextureSourceKind::material_channel;
  texture.texture_source.target = material;
  texture.texture_source.channel = channel;
  const auto port = core::graph_property_port(output, core::kShaderBaseColor);
  output.inputs[port] = texture.id;
  output.input_outputs.resize(output.inputs.size());
  output.input_outputs[port] = "color";
  graph.nodes.push_back(std::move(texture));
  return graph;
}

}  // namespace

MaterialPreviewSurface material_preview_surface(const core::Document& document, const core::Uuid& material,
                                                const std::optional<core::GraphChannelView>& display,
                                                double tiling) {
  MaterialPreviewSurface result;
  auto& resolved = result.material;
  resolved.material = material;
  resolved.surface = core::new_surface_material();
  // Missing Material: the neutral defaults of procedural-materials.md 8.
  resolved.surface.base_color = {.5f, .5f, .5f, 1};
  resolved.surface.metallic = 0;
  resolved.surface.roughness = .5f;
  // Tiling repeats the textures across the mesh's UVs, as a tag's Mapping would.
  resolved.mapping.scale = {tiling, tiling};
  resolved.mapping.wrap_u = resolved.mapping.wrap_v = 0;
  if (!core::is_material(document, material)) return result;
  std::optional<core::NodeGraphTag> graph;
  core::MaterialChannelRequest viewer;
  if (display) {
    // One output, or the Viewer, shown unlit as an image on the mesh. A Viewer has no channel
    // source of its own: its capture replaces the texture slot's binding below.
    const auto channel = display->viewer() || display->output.empty() ? main_output(document, material) : display->output;
    graph = display_graph(material, channel);
    if (display->viewer()) {
      viewer.material = material;
      viewer.viewer = display->viewer_tag;
      viewer.key = core::material_viewer_key(material, display->viewer_tag);
    }
  } else {
    graph = core::material_object_graph(document, material);
  }
  if (!graph) return result;
  (void)core::apply_material_graph(document, *graph, 0, 0, resolved);
  if (!viewer.key.empty() && !resolved.program_textures.empty()) {
    auto& binding = resolved.program_textures.front().binding;
    binding.material_channel.clear();
    binding.artboard = viewer.key;
    result.requests.push_back(viewer);
    return result;
  }
  core::append_material_channel_requests(result.requests, resolved.program_textures);
  return result;
}

}  // namespace vecto::ui::windows
