#include "material_texture_overlay.hpp"
#include "ui_canvas_theme.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/material_commands.hpp"
#include "vecto/core/constraint_commands.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/published_frame.hpp"
#include "vecto/core/document_algorithms.hpp"
#include <algorithm>
namespace vecto::ui::windows {
std::vector<renderer::CanvasOverlay::PerspectiveLine> material_texture_bounds(core::EditorServices& editor) {
  std::vector<renderer::CanvasOverlay::PerspectiveLine> result;
  const auto& doc=editor.session.document();
  auto materials=editor.materials.inspected_materials();
  for(const auto& id:editor.constraints.selected_tags())
    if(const auto* tag=doc.surface_materials.find_tag(id))materials.push_back(tag->material);
  const auto& selection=editor.session.selection().ordered;
  const auto& proxies=editor.frame.scene().manipulation_proxies;
  const auto color=canvas_theme_palette().catcher_outline_selected;
  // Group sources of the Materials' Canvas Texture nodes (shader-graph.md 5.5).
  for(const auto& material:doc.surface_materials.all().items) {
    if(!material.graph)continue;
    for(const auto& node:material.graph->nodes) {
      const auto& source=node.texture_source;
      if(source.kind!=core::GraphTextureSourceKind::group || !doc.find_group(source.target))continue;
      if(std::ranges::find(materials,material.id)==materials.end() &&
         std::ranges::find(selection,source.target)==selection.end())continue;
      const auto proxy=std::ranges::find(proxies,source.target,&core::ManipulationProxy::owner);
      if(proxy==proxies.end())continue;
      const auto& b=source.bounds;
      const std::array<core::Point,4> local{{{b.x,b.y},{b.x+b.width,b.y},{b.x+b.width,b.y+b.height},{b.x,b.y+b.height}}};
      for(unsigned i=0;i<4;++i)result.push_back({core::transform_point(proxy->world_matrix,local[i]),
        core::transform_point(proxy->world_matrix,local[(i+1)%4]),color});
    }
  }
  return result;
}
}
