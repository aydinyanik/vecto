#pragma once
#include "vecto/core/appearance.hpp"
#include <algorithm>
#include <limits>
#include <string_view>

namespace vecto::core {
inline std::string stroke_width_animation_property(const Uuid& entry,const Uuid& knot,std::string_view field) {
  return "appearance.entry."+entry.text()+".width.point."+knot.text()+"."+std::string(field);
}
template<class Point,class Visitor>
bool visit_stroke_width_field(Point& point,std::string_view field,Visitor&& visit) {
  constexpr double largest=std::numeric_limits<double>::max();
#define WIDTH_FIELD(MEMBER,LOW,HIGH) if(field==#MEMBER) return visit(point.MEMBER,double(LOW),double(HIGH));
#include "stroke_width_animation_fields.inc"
#undef WIDTH_FIELD
  return false;
}
inline void sort_stroke_width_profile(std::vector<StrokeWidthKnot>& profile) {
  std::ranges::sort(profile,[](const auto& a,const auto& b) {
    return a.position!=b.position ? a.position<b.position : a.id.text()<b.id.text();
  });
}
} // namespace vecto::core
