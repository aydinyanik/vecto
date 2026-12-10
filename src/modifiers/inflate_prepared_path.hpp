#pragma once
#include "inflate_elastic_solver.hpp"
#include "vecto/geometry/path_gradient.hpp"

namespace vecto::core {
// Immutable reference shared by ordinary evaluation, History paths and replay
// checkpoints without sharing mutable forces or simulation state.
struct InflatePreparedPath final {
  std::shared_ptr<const CanonicalPath> input;
  geometry::ArcLengthTable arc_length;
  std::vector<inflate_detail::Skin> skins;
  inflate_detail::SkinReference reference;
  double tension{};
  std::size_t contours{}, points{};
  bool open{};
  std::optional<std::string> warning;
};

inline std::shared_ptr<const InflatePreparedPath> prepare_inflate_path(
    const std::shared_ptr<const CanonicalPath>& input, double tension) {
  auto prepared=std::make_shared<InflatePreparedPath>();
  prepared->input=input; prepared->tension=tension;
  prepared->arc_length=geometry::build_arc_length_table(*input,EvaluationQuality::final);
  const auto& table=prepared->arc_length;
  prepared->contours=table.contours.size();
  std::size_t first{};
  for (std::size_t c=0;c<table.contours.size();++c) {
    std::size_t end=first+1;
    while (end<input->elements.size() && input->elements[end].verb!=PathVerb::move) ++end;
    const auto& contour=table.contours[c];
    if (!contour.closed || contour.segments.empty()) {
      prepared->open=true; first=end; continue;
    }
    const auto segments=std::ranges::count_if(contour.segments,
        [](const auto& segment) { return segment.length>1e-10; });
    double area{};
    const auto origin=contour.segments.front().cubic.front();
    for (const auto& segment:contour.segments) {
      if (segment.kind==geometry::ArcLengthSegmentKind::line)
        area+=.5*inflate_detail::cross(inflate_detail::sub(segment.cubic[0],origin),
                                     inflate_detail::sub(segment.cubic[3],origin));
      else area+=inflate_detail::cubic_area(segment.cubic,origin);
    }
    if (segments==0 || std::abs(area)<1e-10) {
      prepared->warning="Inflate / Deflate needs closed contours with nonzero area"; return prepared;
    }
    const auto count=std::clamp<std::size_t>(segments*8,128,512);
    prepared->points+=count;
    if (prepared->points>4096) {
      prepared->warning="Inflate / Deflate membrane sample budget exceeded"; return prepared;
    }
    auto& skin=prepared->skins.emplace_back();
    skin.first=first; skin.end=end; skin.contour=c;
    skin.area=area; skin.perimeter=contour.length;
    skin.rest.resize(count); skin.drive.resize(count); skin.sources.resize(count); skin.parameters.resize(count);
    for (std::size_t i=0;i<count;++i) {
      // Uniform arc length keeps stiffness independent of authored knot density.
      const auto coordinate=geometry::path_coordinate_at(table,c,double(i)/count);
      skin.rest[i]=coordinate.point; skin.parameters[i]=coordinate.parameter;
      skin.sources[i]=std::min(first+coordinate.segment+1,end-1);
    }
    first=end;
  }
  prepared->reference=inflate_detail::prepare_skins(prepared->skins,input->fill_rule,tension);
  return prepared;
}
} // namespace vecto::core
