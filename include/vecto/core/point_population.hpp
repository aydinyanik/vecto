#pragma once
#include "document_algorithms.hpp"
#include "document_intents.hpp"
#include <cmath>
#include <numbers>
namespace vecto::core {
[[nodiscard]] Color point_display_color(Color base,const PointCloudPoint& point);
inline AffineTransform point_matrix(const PointCloudPoint& p) {
  if(p.linear)return {(*p.linear)[0],(*p.linear)[1],(*p.linear)[2],(*p.linear)[3],p.position.x,p.position.y};
  TransformIntent t;t.position=p.position;t.rotation=p.rotation;t.scale=p.scale;return affine_from(t);
}
inline void set_point_matrix(PointCloudPoint& p,const AffineTransform& m) {
  p.position={m.tx,m.ty};p.rotation=std::atan2(m.b,m.a)*180.0/std::numbers::pi;
  p.scale={std::hypot(m.a,m.b),std::hypot(m.c,m.d)};
  p.linear=std::array{m.a,m.b,m.c,m.d};
}
inline bool valid_point_attributes(const PointCloudPoint& p) {
  return is_finite(p.value)&&p.value>=0&&p.value<=1&&is_finite(p.opacity)&&p.opacity>=0&&p.opacity<=1&&
    valid_color(p.color)&&is_finite(p.scale.x)&&is_finite(p.scale.y)&&
    std::abs(p.scale.x)<=1e9&&std::abs(p.scale.y)<=1e9&&
    is_finite(p.hue)&&is_finite(p.saturation)&&is_finite(p.lightness)&&
    (!p.linear||std::ranges::all_of(*p.linear,[](double x){return is_finite(x)&&std::abs(x)<=1e9;}));
}
}
