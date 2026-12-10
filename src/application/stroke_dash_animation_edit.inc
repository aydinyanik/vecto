#include "appearance_component_animation_edit.inc"
bool prepare_stroke_dash_animation(Document& candidate,const Document& source,const Document& displayed,
    const std::vector<AppearanceEntrySelection>& selections,const AppearanceProperties& p,
    bool auto_key,std::int32_t frame,AnimationInterpolation interpolation) {
  if(!has_dash_animation_patch(p)) return true;
  std::vector<AnimationSample> keys;
  std::vector<AppearanceEntrySelection> seen;
  for(const auto& selection:selections) {
    if(std::ranges::find(seen,selection)!=seen.end()) continue;
    seen.push_back(selection);
    const auto* base=selected_appearance_entry(source,selection);
    const auto* shown=selected_appearance_entry(displayed,selection);
    auto* next=selected_appearance_entry(candidate,selection);
    if(!base || !shown || !next || next->kind!=AppearanceEntryKind::stroke) return false;
    auto& parts=next->dash_pattern;
    for(const auto& part:base->dash_pattern) if(std::ranges::find(parts,part.id,&StrokeDashPart::id)==parts.end()) {
      if(has_animation_tracks_with_prefix(source,selection.target.id,
          stroke_dash_animation_property(next->id,part.id,{}))) return false;
    }
    for(std::size_t i=0;i<parts.size();++i) {
      auto& part=parts[i];
      const auto old=std::ranges::find(base->dash_pattern,part.id,&StrokeDashPart::id);
      const auto visible=std::ranges::find(shown->dash_pattern,part.id,&StrokeDashPart::id);
      const bool changed=old==base->dash_pattern.end() || (p.dash_edit && p.dash_edit->index==i) ||
          (p.dash_pattern && (visible==shown->dash_pattern.end() || part.length!=visible->length));
      if(!stage_appearance_component(candidate,selection.target.id,changed,part.length,
          old!=base->dash_pattern.end() ? &old->length : nullptr,
          [&] { return stroke_dash_animation_property(next->id,part.id); },auto_key,keys)) return false;
    }
  }
  for(const auto& key:keys)
    if(!candidate.upsert_animation_key(key.owner,key.property,frame,key.value,interpolation)) return false;
  return true;
}
