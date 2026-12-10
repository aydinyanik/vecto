#include "appearance_component_animation_edit.inc"
bool prepare_stroke_width_animation(Document& candidate,const Document& source,const Document& displayed,
    const std::vector<AppearanceEntrySelection>& selections,const AppearanceProperties& properties,
    bool auto_key,std::int32_t frame,AnimationInterpolation interpolation) {
  if(!properties.stroke_width_profile) return true;
  std::vector<AnimationSample> keys;
  std::vector<AppearanceEntrySelection> seen;
  const auto* primary_entries = selections.empty() ? nullptr : source.appearance.appearance_entries(selections.front().target);
  const auto* primary_shown_entries = selections.empty() ? nullptr : displayed.appearance.appearance_entries(selections.front().target);
  if (!primary_entries || !primary_shown_entries) return false;
  const auto primary = std::ranges::find(*primary_entries, selections.front().entry, &AppearanceEntry::id);
  const auto primary_shown = std::ranges::find(*primary_shown_entries, selections.front().entry, &AppearanceEntry::id);
  if (primary == primary_entries->end() || primary_shown == primary_shown_entries->end()) return false;
  for(const auto& selection:selections) {
    if(std::ranges::find(seen,selection)!=seen.end()) continue;
    seen.push_back(selection);
    const auto* before=selected_appearance_entry(source,selection);
    const auto* shown=selected_appearance_entry(displayed,selection);
    auto* next=selected_appearance_entry(candidate,selection);
    if(!before || !shown || !next || next->kind!=AppearanceEntryKind::stroke) return false;
    auto& points=next->stroke_width_profile;
    if (selection != selections.front() && !points.empty()) {
      const auto& source_points = primary->stroke_width_profile;
      // Width knots are not fixed endpoints. Shared-contour knots correspond by
      // authored ordinal; contour-specific handles remain scoped to their path.
      if (points.size() != source_points.size()) return false;
      auto mapped = shown->stroke_width_profile;
      for (const auto& point : points) {
        const auto original = std::ranges::find(source_points, point.id, &StrokeWidthKnot::id);
        const auto visible = std::ranges::find(primary_shown->stroke_width_profile, point.id, &StrokeWidthKnot::id);
        if (original == source_points.end() || visible == primary_shown->stroke_width_profile.end() ||
            !point.contour.empty()) return false;
        const auto i = static_cast<std::size_t>(original - source_points.begin());
        if (i >= before->stroke_width_profile.size()) { if (point != *visible) return false; continue; }
        const auto target = std::ranges::find(mapped, before->stroke_width_profile[i].id, &StrokeWidthKnot::id);
        if (target == mapped.end() || !target->contour.empty()) return false;
#define WIDTH_FIELD(MEMBER,LOW,HIGH) if (point.MEMBER != visible->MEMBER) target->MEMBER = point.MEMBER;
#include "vecto/core/stroke_width_animation_fields.inc"
#undef WIDTH_FIELD
      }
      points = std::move(mapped);
    }
    for(const auto& point:before->stroke_width_profile)
      if(std::ranges::find(points,point.id,&StrokeWidthKnot::id)==points.end()) {
        if(has_animation_tracks_with_prefix(source,selection.target.id,
            stroke_width_animation_property(next->id,point.id,{}))) return false;
      }
    for(auto& point:points) {
      const auto old=std::ranges::find(before->stroke_width_profile,point.id,&StrokeWidthKnot::id);
      const auto visible=std::ranges::find(shown->stroke_width_profile,point.id,&StrokeWidthKnot::id);
#define WIDTH_FIELD(MEMBER,LOW,HIGH) \
      if(!stage_appearance_component(candidate,selection.target.id, \
          visible==shown->stroke_width_profile.end() || point.MEMBER!=visible->MEMBER,point.MEMBER, \
          old!=before->stroke_width_profile.end() ? &old->MEMBER : nullptr, \
          [&] { return stroke_width_animation_property(next->id,point.id,#MEMBER); },auto_key,keys)) return false;
#include "vecto/core/stroke_width_animation_fields.inc"
#undef WIDTH_FIELD
    }
    sort_stroke_width_profile(points);
  }
  for(const auto& key:keys)
    if(!candidate.upsert_animation_key(key.owner,key.property,frame,key.value,interpolation)) return false;
  return candidate.finite();
}
