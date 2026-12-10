#pragma once
#include "vecto/core/noise.hpp"
#include <algorithm>
#include <cmath>
#include <optional>

namespace vecto::core {
inline bool profile_animation_field_used(std::string_view field,std::size_t index,std::size_t count) {
  return index<count && (field!="position" || (index>0 && index+1<count)) &&
      (!field.starts_with("in.") || index>0) && (!field.starts_with("out.") || index+1<count);
}
template<class Point,class Visitor>
bool visit_profile_animation_field(Point& point,std::string_view field,Visitor&& visit,
    double minimum=0.0,double maximum=1.0,double handle_extent=-1.0) {
  if(handle_extent<0.0) handle_extent=maximum-minimum;
#define PROFILE_FIELD(ID,MEMBER,LOW,HIGH) if(field==ID) return visit(point.MEMBER,double(LOW),double(HIGH));
#include "profile_animation_fields.inc"
#undef PROFILE_FIELD
  return false;
}
// Endpoints correspond by role; interiors correspond by authored ordinal. An
// absent interior has no counterpart (never substitute an endpoint or sample).
inline std::optional<std::size_t> corresponding_profile_index(
    std::size_t index, std::size_t source_count, std::size_t target_count) {
  if (source_count < 2 || target_count < 2 || index >= source_count) return std::nullopt;
  if (index + 1 == source_count) return target_count - 1;
  if (index == 0 || index + 1 < target_count) return index;
  return std::nullopt;
}
// A growing replacement keeps coincident interior points before reusing the
// remaining IDs in authored order. This avoids moving an existing animated
// midpoint onto a newly inserted point when animation restores base values.
template<class ProfilePoint>
inline std::vector<ProfilePoint> profile_replacement_with_ids(
    std::vector<ProfilePoint> result, const std::vector<ProfilePoint>& current,
    bool retain_new_ids = false) {
  std::vector<std::size_t> retained(result.size(), current.size());
  std::vector<bool> used(current.size());
  const auto retain = [&](std::size_t i, std::size_t j) { retained[i] = j; used[j] = true; };
  if (!result.empty() && !current.empty()) retain(0, 0);
  if (result.size() > 1 && current.size() > 1) retain(result.size() - 1, current.size() - 1);
  if constexpr (requires { current.front().position; }) {
    if (result.size() > current.size() && current.size() > 2) {
      std::size_t previous_result = 0, previous_current = 0;
      for (std::size_t j = 1; j + 1 < current.size(); ++j) {
        // Leave enough slots on either side to retain the other points in order.
        for (std::size_t i = previous_result + j - previous_current;
             i <= result.size() - current.size() + j; ++i) {
          if (result[i].position != current[j].position) continue;
          retain(i, j); previous_result = i; previous_current = j; break;
        }
      }
    }
  }
  std::size_t next = 1;
  for (std::size_t i = 1; i + 1 < result.size(); ++i) {
    if (retained[i] < current.size()) next = retained[i] + 1;
    else if (next + 1 < current.size() && !used[next]) { retain(i, next); ++next; }
  }
  for (std::size_t i = 0; i < result.size(); ++i) {
    if (retained[i] < current.size()) result[i].id = current[retained[i]].id;
    else if (!retain_new_ids || result[i].id.empty() || std::ranges::any_of(current,
        [&](const auto& point) { return point.id == result[i].id; })) result[i].id = make_uuid_v7();
  }
  return result;
}

// Ordinal correspondence is only an edit-time mapping. Persist each owner's IDs
// and preserve its unedited coordinates, including sampled companion handles.
template<class ProfilePoint>
inline std::optional<std::vector<ProfilePoint>> corresponding_profile_edit(
    const std::vector<ProfilePoint>& primary, const std::vector<ProfilePoint>& target,
    const std::vector<ProfilePoint>& requested, bool retain_new_ids, bool replace_values = false,
    bool allow_mixed_counts = false, bool allow_replacement_interiors = true) {
  if (replace_values && primary.size() == target.size() && primary.size() >= 2 && requested.size() > target.size()) {
    if (requested.front().id != primary.front().id || requested.back().id != primary.back().id) return std::nullopt;
    return profile_replacement_with_ids(requested, target, retain_new_ids);
  }
  if (primary.size() != target.size()) {
    if (!allow_mixed_counts || primary.size() < 2 || target.size() < 2) return std::nullopt;
    // Explicit defaults/presets retain owner-local endpoint and interior IDs.
    // Callers can restrict replacement interiors; they still reject removal of
    // any retained track, including disabled tracks. Ordinary edits leave
    // unmatched points and all topology untouched.
    if (replace_values) {
      if (requested.size() < 2 || (requested.size() != 2 && !allow_replacement_interiors) ||
          requested.front().id != primary.front().id ||
          requested.back().id != primary.back().id) return std::nullopt;
      return profile_replacement_with_ids(requested, target, retain_new_ids);
    }
    if (requested.size() != primary.size()) return std::nullopt;
    auto result = target;
    for (std::size_t i = 0; i < primary.size(); ++i) {
      if (requested[i].id != primary[i].id) return std::nullopt;
      const auto mapped = corresponding_profile_index(i, primary.size(), target.size());
      if (!mapped) {
        if (requested[i] != primary[i]) return std::nullopt;
        continue;
      }
      auto& point = result[*mapped];
#define PROFILE_FIELD(ID,MEMBER,LOW,HIGH) \
      if (profile_animation_field_used(ID,i,primary.size()) && requested[i].MEMBER != primary[i].MEMBER) \
        point.MEMBER = requested[i].MEMBER;
#include "profile_animation_fields.inc"
#undef PROFILE_FIELD
      if constexpr (requires { point.tangents_linked; })
        if (requested[i].tangents_linked != primary[i].tangents_linked)
          point.tangents_linked = requested[i].tangents_linked;
    }
    return result;
  }
  auto result = requested;
  for (auto& point : result) {
    const auto original = std::ranges::find(primary, point.id, &ProfilePoint::id);
    if (original == primary.end()) {
      if (!retain_new_ids) point.id = make_uuid_v7();
      continue;
    }
    const auto& companion = target[static_cast<std::size_t>(original - primary.begin())];
    point.id = companion.id;
    if (!replace_values) {
#define PROFILE_FIELD(ID,MEMBER,LOW,HIGH) if (point.MEMBER == original->MEMBER) point.MEMBER = companion.MEMBER;
#include "profile_animation_fields.inc"
#undef PROFILE_FIELD
      if constexpr (requires { point.tangents_linked; })
        if (point.tangents_linked == original->tangents_linked)
          point.tangents_linked = companion.tangents_linked;
    }
  }
  return result;
}
// Preserve authored point order/IDs. Only disposable sampled positions and
// handles are bounded; valid profiles remain exact, including their endpoints.
template<class ProfilePoint>
inline void bound_sampled_profile(std::vector<ProfilePoint>& points,double minimum=0.0,double maximum=1.0,
    bool bound_unused_handles=true,std::optional<double> handle_minimum=std::nullopt,bool adjacent_handles=true) {
  if(points.size()<2) return;
  const auto control_minimum=handle_minimum.value_or(minimum);
  bool valid=points.front().position==0.0 && points.back().position==1.0;
  for(std::size_t i=0;valid && i<points.size();++i) {
    const auto& p=points[i];
    const auto previous=i ? points[i-1].position : 0.0;
    const auto next=i+1<points.size() ? points[i+1].position : 1.0;
    valid=std::isfinite(p.position) && std::isfinite(p.value) && p.position>=0 && p.position<=1 &&
        (!i || p.position>previous) && p.value>=minimum && p.value<=maximum &&
        std::isfinite(p.in_handle.x) && std::isfinite(p.in_handle.y) &&
        std::isfinite(p.out_handle.x) && std::isfinite(p.out_handle.y) &&
        (!adjacent_handles || (p.in_handle.x<=0 && p.out_handle.x>=0)) &&
        (adjacent_handles ?
          (((!i && !bound_unused_handles) || p.position+p.in_handle.x>=previous) &&
           ((i+1==points.size() && !bound_unused_handles) || p.position+p.out_handle.x<=next)) :
          (p.position+p.in_handle.x>=0 && p.position+p.in_handle.x<=1 &&
           p.position+p.out_handle.x>=0 && p.position+p.out_handle.x<=1)) &&
        p.value+p.in_handle.y>=control_minimum && p.value+p.in_handle.y<=maximum &&
        p.value+p.out_handle.y>=control_minimum && p.value+p.out_handle.y<=maximum;
  }
  if(valid) return;
  points.front().position=0.0; points.back().position=1.0;
  double upper=1.0;
  for(std::size_t i=points.size()-1;i-->1;) {
    upper=std::nextafter(upper,0.0);
    points[i].position=std::min(points[i].position,upper);
  }
  for(std::size_t i=1;i+1<points.size();++i)
    points[i].position=std::max(points[i].position,std::nextafter(points[i-1].position,1.0));
  const auto relative=[](double origin,double handle,double low,double high) {
    handle=std::clamp(handle,low-origin,high-origin);
    if(origin+handle<low || origin+handle>high) handle=std::nextafter(handle,0.0);
    return handle;
  };
  for(std::size_t i=0;i<points.size();++i) {
    auto& point=points[i]; point.value=std::clamp(point.value,minimum,maximum);
    const auto previous=i ? points[i-1].position : 0.0;
    const auto next=i+1<points.size() ? points[i+1].position : 1.0;
    if(i || bound_unused_handles) point.in_handle.x=relative(point.position,point.in_handle.x,adjacent_handles ? previous : 0.0,adjacent_handles ? point.position : 1.0);
    if(i+1<points.size() || bound_unused_handles) point.out_handle.x=relative(point.position,point.out_handle.x,adjacent_handles ? point.position : 0.0,adjacent_handles ? next : 1.0);
    point.in_handle.y=relative(point.value,point.in_handle.y,control_minimum,maximum);
    point.out_handle.y=relative(point.value,point.out_handle.y,control_minimum,maximum);
  }
}
} // namespace vecto::core
