#include "vignette_canvas_guides.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/tool_commands.hpp"
#include "vecto/core/published_frame.hpp"
namespace vecto::ui::windows {
std::optional<renderer::VignetteOverlay> vignette_canvas_guides(const core::EditorServices& editor) {
  if (editor.tools.widget_mode() != core::CanvasWidgetMode::parameter_widgets || editor.session.selection().ordered.size()!=1) return {};
  const auto selected=editor.session.selected_effect(); if (!selected) return {};
  const auto owner=*editor.session.selection().primary;
  const auto find=[&](const auto& styles,core::AffineTransform matrix)->std::optional<renderer::VignetteOverlay> {
    for(const auto& style:styles) for(const auto& effect:style.effects)
      if(style.definition==selected->definition && effect.effect==selected->effect && effect.enabled &&
          effect.type==core::EffectType::vignette && effect.vignette_contour)
        return renderer::VignetteOverlay{effect.vignette_contour,effect.vignette,matrix};
    return {};
  };
  for(const auto& item:editor.frame.scene().items) if(item.owner==owner)
    if(auto guide=find(item.style_program,item.world_matrix)) return guide;
  for(const auto& scope:editor.frame.scene().paint_scopes) if(scope.owner==owner)
    if(auto guide=find(scope.filters,{})) return guide;
  return {};
}
}
