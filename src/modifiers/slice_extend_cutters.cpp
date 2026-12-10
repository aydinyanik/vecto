#include "slice_extend_path.hpp"
#include "vecto/core/document_algorithms.hpp"

namespace vecto::core {
using namespace slice_detail;
std::shared_ptr<const SliceExtendCutters> prepare_slice_extend_cutters(
    const BendIntent& intent, std::span<const DrawItem> sources, AffineTransform to_modifier, Rect bounds) {
  auto result=std::make_shared<SliceExtendCutters>();
  auto fingerprint=std::make_shared<CanonicalPath>();
  std::size_t nodes{};
  const auto visit=[&](const DrawItem& item) {
    if (++nodes>4096 || result->warning) return;
    if (!item.path) return;
    const auto path=transform_canonical_path(item.path,compose(to_modifier,item.world_matrix));
    fingerprint->elements.insert(fingerprint->elements.end(),path->elements.begin(),path->elements.end());
    const auto table=geometry::build_arc_length_table(*path,EvaluationQuality::final);
    for (const auto& contour:table.contours) {
      if (result->curves.size()>=64) { result->warning="Slice Extend supports up to 64 cutter contours"; return; }
      if (contour.segments.empty() || contour.length<1e-8) continue;
      SliceExtendCutter cutter; cutter.closed=contour.closed;
      for (const auto& segment:contour.segments) {
        auto p=segment.cubic;
        if (segment.kind==geometry::ArcLengthSegmentKind::line)
          p={p[0],mix(p[0],p[3],1.0/3),mix(p[0],p[3],2.0/3),p[3]};
        cutter.spans.push_back(p);
      }
      if (!cutter.closed && intent.slice_extend.extend_ends) {
        const auto start=cutter.spans.front()[0], end=cutter.spans.back()[3];
        const double reach=4*(std::hypot(bounds.width,bounds.height)+
            length(sub(start,{bounds.x,bounds.y}))+length(sub(end,{bounds.x,bounds.y}))+1);
        const auto before=sub(start,mul(unit(tangent(cutter.spans.front(),0)),reach));
        const auto after=add(end,mul(unit(tangent(cutter.spans.back(),1)),reach));
        cutter.spans.insert(cutter.spans.begin(),{before,mix(before,start,1.0/3),mix(before,start,2.0/3),start});
        cutter.spans.push_back({end,mix(end,after,1.0/3),mix(end,after,2.0/3),after});
      }
      double area{};
      cutter.path.elements.push_back({PathVerb::move,{{cutter.spans.front()[0]}}});
      for (const auto& p:cutter.spans) {
        std::vector<Point> points{p[0]};
        if (!flatten_curve(p,points,.02) || points.size()>8192) {
          result->warning="Slice Extend cutter exceeded its curve sampling budget"; return;
        }
        for (std::size_t i=1;i<points.size();++i) area+=cross(points[i-1],points[i]);
        cutter.chords.push_back(std::move(points));
        cutter.path.elements.push_back({PathVerb::cubic,{{p[1],p[2],p[3]}}});
      }
      if (cutter.closed) cutter.path.elements.push_back({PathVerb::close,{}});
      cutter.orientation=cutter.closed && area<0 ? -1 : 1;
      update_bounds(cutter.path); result->curves.push_back(std::move(cutter));
    }
  };
  for (const auto& item:sources) {
    visit(item);
    if (nodes>4096 || result->warning) break;
  }
  if (nodes>4096) result->warning="Slice Extend cutters exceeded their evaluated source budget";
  if (result->curves.empty() && !result->warning)
    result->warning="Assign a cutter with evaluated vector geometry";
  update_bounds(*fingerprint); result->fingerprint_path=std::move(fingerprint);
  return result;
}
} // namespace vecto::core
