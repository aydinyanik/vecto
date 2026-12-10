#pragma once
// Per-component Stroke width and dash staging share entry lookup, removed-component
// track protection and the active-track/Auto Key route that restores base intent.
template <class D> match_const_t<D, AppearanceEntry>* selected_appearance_entry(D& document,
    const AppearanceEntrySelection& selection) {
  auto* entries=appearance_entries_in(document, selection.target);
  if(!entries) return nullptr;
  const auto found=std::ranges::find(*entries,selection.entry,&AppearanceEntry::id);
  return found==entries->end() ? nullptr : &*found;
}

bool has_animation_tracks_with_prefix(const Document& source,const Uuid& owner,std::string_view prefix) {
  return std::ranges::any_of(source.base_animation_tracks(),[&](const auto& track) {
    return track.owner==owner && track.property.starts_with(prefix);
  });
}

// An unchanged component keeps its base value. A changed one is keyed when its
// track is enabled (or Auto Key creates it), restoring the base value if any.
template<class Value,class Address>
bool stage_appearance_component(Document& candidate,const Uuid& owner,bool changed,Value& value,
    const Value* base,Address&& address,bool auto_key,std::vector<AnimationSample>& keys) {
  if(!changed) { if(base) value=*base; return true; }
  const auto property=address();
  if(!animation_component_editable(candidate,{owner,property})) return false;
  const auto* track=candidate.find_base_animation_track(owner,property);
  if(track ? track->enabled : auto_key) {
    keys.push_back({{},owner,property,value});
    if(base) value=*base;
  }
  return true;
}
