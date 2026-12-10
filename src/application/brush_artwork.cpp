#include "vecto/core/brush_library.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/evaluation_commands.hpp"
#include "vecto/core/document_algorithms.hpp"
#include <limits>

namespace vecto::core {
ActionResult capture_brush_artwork(const EditorServices& editor, std::vector<BrushArtShape>& output) {
  std::vector<BrushArtShape> shapes;
  double left=std::numeric_limits<double>::infinity(),top=left,right=-left,bottom=-left;
  std::size_t vertices{};
  // Each selected object becomes its own variant group for random/cycling stamps.
  std::uint32_t variant{};
  const auto append=[&](BrushArtShape shape,const AffineTransform& world) {
    shape.variant=variant;
    if(shape.color.alpha<=0 || shape.contours.empty())return true;
    for(auto& contour:shape.contours) for(auto& point:contour) {
      if(++vertices>16384)return false;
      point=transform_point(world,point);
      left=std::min(left,point.x); top=std::min(top,point.y);
      right=std::max(right,point.x); bottom=std::max(bottom,point.y);
    }
    shapes.push_back(std::move(shape)); return shapes.size()<=128;
  };
  for(const auto& item:editor.evaluation.evaluator().scene().items) {
    const auto owner=editor.evaluation.canvas_selection_owner(item);
    if(!item.paint_visible || !item.path ||
        std::ranges::find(editor.session.selection().ordered,owner)==editor.session.selection().ordered.end()) continue;
    variant=static_cast<std::uint32_t>(std::min<std::ptrdiff_t>(127,
        std::ranges::find(editor.session.selection().ordered,owner)-editor.session.selection().ordered.begin()));
    const auto table=geometry::build_arc_length_table(*item.path,EvaluationQuality::preview);
    const auto capture=[&](const EvaluatedAppearanceEntry& entry) {
      if(entry.opacity<=0)return true;
      if(entry.kind==AppearanceEntryKind::fill) {
        BrushArtShape shape; shape.color=entry.color; shape.color.alpha*=entry.opacity;
        shape.even_odd=item.path->fill_rule==FillRule::even_odd;
        for(const auto& contour:table.contours) {
          std::vector<Point> points;
          for(const auto& segment:contour.segments) {
            if(points.empty())points.push_back(segment.cubic.front());
            if(segment.kind==geometry::ArcLengthSegmentKind::line)points.push_back(segment.cubic.back());
            else for(const auto& leaf:segment.leaves)points.push_back(leaf.cubic.back());
          }
          if(points.size()>=3)shape.contours.push_back(std::move(points));
        }
        return append(std::move(shape),item.world_matrix);
      }
      if(entry.brush_coverage) {
        for(const auto& mark:entry.brush_coverage->marks) {
          auto color=mark.color.value_or(entry.color); color.alpha*=entry.opacity*mark.opacity;
          if(!append({mark.contours,color,mark.even_odd},item.world_matrix))return false;
        }
        return true;
      }
      auto color=entry.color; color.alpha*=entry.opacity;
      return append({geometry::variable_width_stroke_coverage(entry,table),color},item.world_matrix);
    };
    for(const auto& entry:item.appearance_program) if(!capture(entry))
      return {false,"Artwork exceeds the brush snapshot limit (128 paint shapes / 16,384 vertices)"};
    for(const auto& style:item.style_program) for(const auto& entry:style.entries) if(!capture(entry))
      return {false,"Artwork exceeds the brush snapshot limit (128 paint shapes / 16,384 vertices)"};
  }
  if(shapes.empty() || bottom-top<=1e-8)return {false,"Select vector artwork with a visible fill or Stroke"};
  const double height=bottom-top, x=(left+right)/2,y=(top+bottom)/2;
  for(auto& shape:shapes) for(auto& contour:shape.contours) for(auto& point:contour)
    point={(point.x-x)/height,(point.y-y)/height};
  if(!valid_brush_art(shapes))return {false,"Artwork is too wide or contains invalid brush contours"};
  output=std::move(shapes); return {true,{}};
}
}  // namespace vecto::core
