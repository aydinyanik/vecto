#pragma once
#include "vecto/core/appearance.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

namespace vecto::core {
enum class TransitionHandleRole : std::uint8_t { progress, softness, position, angle, scale, spacing };
struct TransitionHandleLayout final {
  std::array<Point,5> points{};
  std::array<TransitionHandleRole,5> roles{};
  std::size_t count{};
  Point anchor{};
};
inline bool transition_mapping_handles(const TransitionSettings& s) noexcept {
  return s.mode == TransitionMode::luma || s.mode == TransitionMode::noise;
}
// Ordinary objects use owner-local bounds. Combined groups/FX Layers use their
// composite's world-space input bounds; no authored coordinate conversion occurs.
inline TransitionHandleLayout transition_handle_layout(const TransitionSettings& s, Rect bounds) noexcept {
  TransitionHandleLayout result;
  const double w = std::max(bounds.width,1e-6), h = std::max(bounds.height,1e-6);
  const double radius = std::hypot(w,h)*.5, margin = std::max(std::min(w,h)*.12,12.0);
  const double angle = s.angle*std::numbers::pi/180.0;
  const Point axis{std::cos(angle),std::sin(angle)}, side{-axis.y,axis.x};
  Point center{bounds.x+w*s.center_x,bounds.y+h*s.center_y};
  if (s.mode == TransitionMode::pattern || s.mode == TransitionMode::slide)
    center = {bounds.x+w*.5,bounds.y+h*.5};
  if (transition_mapping_handles(s)) center = {
      bounds.x+w*(.5-s.map_scale*(axis.x*s.map_x+side.x*s.map_y)),
      bounds.y+h*(.5-s.map_scale*(axis.y*s.map_x+side.y*s.map_y))};
  result.anchor = center;
  const auto at = [&](Point direction,double distance) { return Point{center.x+direction.x*distance,center.y+direction.y*distance}; };
  const auto add = [&](TransitionHandleRole role,Point point) {
    result.roles[result.count]=role; result.points[result.count++]=point;
  };
  Point progress{bounds.x+w*s.progress,bounds.y-margin*2};
  if (s.mode == TransitionMode::directional)
    progress = at(axis,(std::abs(axis.x)*w+std::abs(axis.y)*h)*(s.progress-.5));
  if (s.mode == TransitionMode::shape || s.mode == TransitionMode::doors) progress = at(axis,radius*s.progress);
  if (s.mode == TransitionMode::radial) {
    const double sweep = angle+(s.reverse ? -1 : 1)*s.progress*2*std::numbers::pi/s.segments;
    progress = at({std::sin(sweep),-std::cos(sweep)},radius);
  }
  // Keep the edge/size rail separate from the center and aspect handles.
  if (s.mode == TransitionMode::directional || s.mode == TransitionMode::doors || s.mode == TransitionMode::shape) {
    progress.x += side.x*margin*2; progress.y += side.y*margin*2;
  }
  add(TransitionHandleRole::progress,progress);
  add(TransitionHandleRole::softness,{bounds.x+w*s.softness,bounds.y+h+margin});
  if (s.mode != TransitionMode::pattern && s.mode != TransitionMode::slide)
    add(TransitionHandleRole::position,center);
  add(TransitionHandleRole::angle,at(axis,radius+margin*2));
  if (s.mode == TransitionMode::shape || transition_mapping_handles(s))
    add(TransitionHandleRole::scale,at(axis,radius*.5*(s.mode == TransitionMode::shape ? s.aspect : s.map_scale)));
  else if (s.mode == TransitionMode::pattern) {
    const double x = s.pattern == TransitionPattern::comb ? 0 : 1.0/s.columns;
    const double y = s.pattern == TransitionPattern::blinds ? 0 : 1.0/s.rows;
    add(TransitionHandleRole::spacing,{center.x+w*(axis.x*x+side.x*y),center.y+h*(axis.y*x+side.y*y)});
  }
  return result;
}
// angle_delta is an unwrapped gesture angle (radians), supplied by the pointer
// transaction. Only addressed components are returned: no sampled companions.
inline TransitionPatch transition_handle_patch(const TransitionSettings& s, Rect bounds,
    TransitionHandleRole role, Point delta, double angle_delta) noexcept {
  TransitionPatch patch;
  const double w=std::max(bounds.width,1e-6),h=std::max(bounds.height,1e-6);
  const double angle=s.angle*std::numbers::pi/180.0;
  const Point axis{std::cos(angle),std::sin(angle)},side{-axis.y,axis.x};
  const double along=delta.x*axis.x+delta.y*axis.y;
  const double radius=std::hypot(w,h)*.5;
  switch (role) {
    case TransitionHandleRole::progress: {
      double change=delta.x/w;
      if (s.mode==TransitionMode::directional) change=along/(std::abs(axis.x)*w+std::abs(axis.y)*h);
      if (s.mode==TransitionMode::doors || s.mode==TransitionMode::shape) change=along/radius;
      if (s.mode==TransitionMode::radial) change=angle_delta*s.segments/(2*std::numbers::pi)*(s.reverse ? -1 : 1);
      patch.progress=std::clamp(s.progress+change,0.0,1.0); break;
    }
    case TransitionHandleRole::softness: patch.softness=std::clamp(s.softness+delta.x/w,0.0,1.0); break;
    case TransitionHandleRole::position:
      if (transition_mapping_handles(s)) {
        const double x=(delta.x/w*axis.x+delta.y/h*axis.y)/s.map_scale;
        const double y=(delta.x/w*side.x+delta.y/h*side.y)/s.map_scale;
        if (std::abs(x)>1e-12) patch.map_x=std::clamp(s.map_x-x,-10.0,10.0);
        if (std::abs(y)>1e-12) patch.map_y=std::clamp(s.map_y-y,-10.0,10.0);
      } else {
        if (std::abs(delta.x)>1e-12) patch.center_x=std::clamp(s.center_x+delta.x/w,-10.0,10.0);
        if (std::abs(delta.y)>1e-12) patch.center_y=std::clamp(s.center_y+delta.y/h,-10.0,10.0);
      }
      break;
    case TransitionHandleRole::angle:
      patch.angle=std::clamp(s.angle+angle_delta*180/std::numbers::pi,-360.0,360.0); break;
    case TransitionHandleRole::scale:
      if (s.mode==TransitionMode::shape) patch.aspect=std::clamp(s.aspect+along/(radius*.5),.01,100.0);
      else patch.map_scale=std::clamp(s.map_scale+along/(radius*.5),.01,100.0);
      break;
    case TransitionHandleRole::spacing: {
      const double x=delta.x/w*axis.x+delta.y/h*axis.y;
      const double y=delta.x/w*side.x+delta.y/h*side.y;
      if (s.pattern!=TransitionPattern::comb && std::abs(x)>1e-12)
        patch.columns=static_cast<std::int32_t>(std::clamp(std::round(1/std::max(1.0/s.columns+x,1.0/256)),1.0,256.0));
      if (s.pattern!=TransitionPattern::blinds && std::abs(y)>1e-12)
        patch.rows=static_cast<std::int32_t>(std::clamp(std::round(1/std::max(1.0/s.rows+y,1.0/256)),1.0,256.0));
      break;
    }
  }
  return patch;
}
} // namespace vecto::core
