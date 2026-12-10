#include "slice_extend_overlay.hpp"

namespace vecto::ui::windows {

void append_slice_extend_guides(const core::EvaluatedScene& scene,const core::BendIntent& intent,
    core::AffineTransform world,double scale,renderer::CanvasOverlay& overlay) {
  if (intent.kind!=core::DeformerKind::slice_extend) return;
  const auto found=scene.slice_cutter_paths.find(intent.id);
  if (found==scene.slice_cutter_paths.end() || !found->second) return;
  core::DrawItem source; source.path=found->second;
  auto guide_intent=intent; guide_intent.slice_extend.extend_ends=false;
  const auto cutters=core::prepare_slice_extend_cutters(guide_intent,std::span{&source,1},{},{});
  if (cutters->warning) return;
  using namespace core::slice_detail;
  const double size=22/std::max(.001,scale);
  for (const auto& cutter:cutters->curves) {
    for (const auto& contour:flatten_path(cutter.path,.25/std::max(.001,scale))) {
      std::vector<core::Point> points;
      for (const auto p:contour.points) points.push_back(core::transform_point(world,p));
      overlay.deformer_guides.push_back(std::move(points));
    }
    const auto table=geometry::build_arc_length_table(cutter.path,core::EvaluationQuality::preview);
    for (const double t:{.2,.5,.8}) {
      const auto coordinate=geometry::path_coordinate_at(table,0,t);
      const auto tangent=geometry::path_tangent_at(table,coordinate);
      const auto local=mul(core::Point{tangent.y,-tangent.x},cutter.orientation*(intent.slice_extend.reverse ? -1 : 1));
      const auto normal=unit(core::Point{world.a*local.x+world.c*local.y,world.b*local.x+world.d*local.y});
      const auto start=core::transform_point(world,coordinate.point);
      for (const double sign:{1.0,-1.0}) {
        if (sign<0 && !intent.slice_extend.symmetric) continue;
        const auto direction=mul(normal,sign),end=add(start,mul(direction,size));
        const auto side=mul(core::Point{-direction.y,direction.x},size*.22);
        const auto back=sub(end,mul(direction,size*.3));
        overlay.deformer_guides.push_back({start,end});
        overlay.deformer_guides.push_back({add(back,side),end,sub(back,side)});
      }
    }
  }
}

}  // namespace vecto::ui::windows
