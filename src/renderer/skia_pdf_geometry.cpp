#include "skia_pdf_geometry.hpp"
#include "include/core/SkPathBuilder.h"
#include "include/core/SkPathEffect.h"
#include "include/core/SkPathUtils.h"
#include "include/core/SkStrokeRec.h"
#include "include/effects/SkDashPathEffect.h"
#include "include/pathops/SkPathOps.h"
#include <vector>

namespace vecto::renderer {

SkMatrix pdf_matrix(const core::AffineTransform& t) {
  return SkMatrix::MakeAll(static_cast<float>(t.a), static_cast<float>(t.c), static_cast<float>(t.tx),
                           static_cast<float>(t.b), static_cast<float>(t.d), static_cast<float>(t.ty),
                           0, 0, 1);
}

SkPath pdf_path(const core::CanonicalPath& path) {
  SkPathBuilder builder(path.fill_rule == core::FillRule::even_odd ? SkPathFillType::kEvenOdd
                                                                   : SkPathFillType::kWinding);
  const auto p = [](core::Point v) { return SkPoint::Make(static_cast<float>(v.x), static_cast<float>(v.y)); };
  for (const auto& e : path.elements) {
    switch (e.verb) {
      case core::PathVerb::move: builder.moveTo(p(e.points[0])); break;
      case core::PathVerb::line: builder.lineTo(p(e.points[0])); break;
      case core::PathVerb::quadratic: builder.quadTo(p(e.points[0]), p(e.points[1])); break;
      case core::PathVerb::cubic: builder.cubicTo(p(e.points[0]), p(e.points[1]), p(e.points[2])); break;
      case core::PathVerb::close: builder.close(); break;
    }
  }
  return builder.detach();
}

std::optional<PdfPathGeometry> pdf_path_geometry(const core::CanonicalPath& path,
                                                 const application::pdf::Stroke* stroke) {
  PdfPathGeometry result{pdf_path(path), {}};
  if (!stroke) return result;
  const auto& s = *stroke;
  auto& style = result.style;
  style.setStyle(SkPaint::kStroke_Style);
  style.setStrokeWidth(static_cast<float>(s.width));
  style.setStrokeCap(s.cap == core::StrokeCap::round ? SkPaint::kRound_Cap
                     : s.cap == core::StrokeCap::square ? SkPaint::kSquare_Cap : SkPaint::kButt_Cap);
  style.setStrokeJoin(s.join == core::StrokeJoin::round ? SkPaint::kRound_Join
                      : s.join == core::StrokeJoin::bevel ? SkPaint::kBevel_Join : SkPaint::kMiter_Join);
  style.setStrokeMiter(static_cast<float>(s.miter_limit));
  if (!s.dash.empty()) {
    std::vector<float> intervals;
    intervals.reserve(s.dash.size());
    for (const double length : s.dash) intervals.push_back(static_cast<float>(length));
    if ((intervals.size() & 1U) != 0U) {
      const std::size_t count = intervals.size();
      for (std::size_t index = 0; index < count; ++index) {
        const auto value = intervals[index];
        intervals.push_back(value);
      }
    }
    auto dash = SkDashPathEffect::Make(intervals, static_cast<float>(s.dash_offset));
    // The dash effect yields the dashed centerline; it is stroked natively.
    SkPathBuilder dashed;
    SkStrokeRec rec(SkStrokeRec::kHairline_InitStyle);
    if (dash && dash->filterPath(&dashed, result.path, &rec)) result.path = dashed.detach();
  }
  if (s.alignment == core::StrokeAlignment::center) return result;
  // Inside/outside alignment: a double-width outline clipped against the filled
  // shape keeps native paint (and its ink) instead of rasterizing.
  SkPaint wide = style;
  wide.setStrokeWidth(static_cast<float>(2 * s.width));
  SkPathBuilder outline;
  skpathutils::FillPathWithPaint(result.path, wide, &outline);
  auto aligned = Op(outline.detach(), pdf_path(path),
                    s.alignment == core::StrokeAlignment::inside ? kIntersect_SkPathOp : kDifference_SkPathOp);
  if (!aligned) return std::nullopt;
  return PdfPathGeometry{*aligned, SkPaint{}};
}

}  // namespace vecto::renderer
