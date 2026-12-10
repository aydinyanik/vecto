// Cancel a modeless brush preview without rolling back unrelated document work.
// A field changed since the last preview is left alone; track/key IDs are retained.
bool AppearanceFamily::restore_brush_settings(const Document& source, const Document& preview,
    const AppearanceEntrySelection& target) {
  const auto entry_in=[&](const Document& document)->const AppearanceEntry* {
    const auto* entries=document.appearance.appearance_entries(target.target); if(!entries)return nullptr;
    const auto found=std::ranges::find(*entries,target.entry,&AppearanceEntry::id);
    return found==entries->end() ? nullptr : &*found;
  };
  const auto* original=entry_in(source);const auto* shown=entry_in(preview);const auto* current=entry_in(doc());
  if(!original || !shown || !current)return true; // Deleted owners stay deleted.
  auto restored=*current;
  const auto restore=[](auto& value,const auto& old,const auto& last) {
    if(old!=last && value==last)value=old;
  };
  restore(restored.stroke_width,original->stroke_width,shown->stroke_width);
  restore(restored.opacity,original->opacity,shown->opacity);
  restore(restored.color,original->color,shown->color);
#define BRUSH_FIELD(TYPE,MEMBER,DEFAULT,LOW,HIGH) restore(restored.MEMBER,original->MEMBER,shown->MEMBER);
#include "vecto/core/brush_fields.inc"
#undef BRUSH_FIELD
  restore(restored.brush_secondary_color,original->brush_secondary_color,shown->brush_secondary_color);
  restore(restored.brush_art,original->brush_art,shown->brush_art);
  restore(restored.brush_behavior.write().secondary,original->brush_behavior.get().secondary,shown->brush_behavior.get().secondary);
  restore(restored.brush_behavior.write().textures,original->brush_behavior.get().textures,shown->brush_behavior.get().textures);
  for(std::size_t i=0;i<brush_channels.size();++i)
    restore(restored.brush_behavior.write().mappings[i].curve,original->brush_behavior.get().mappings[i].curve,shown->brush_behavior.get().mappings[i].curve);
  for_each_brush_component(original->brush_behavior.get(),[&](const std::string& field,const BrushComponentValue& old) {
    std::optional<BrushComponentValue> last,now;
    visit_brush_component(shown->brush_behavior.get(),field,[&](const auto& v,double,double){last=brush_component_value(v);return true;});
    visit_brush_component(restored.brush_behavior.get(),field,[&](const auto& v,double,double){now=brush_component_value(v);return true;});
    if(last && now && *last!=old && *now==*last)(void)apply_brush_edit(restored.brush_behavior.write(),{field,old});
  });
  const auto brush_property=[&](const std::string& property) {
    const auto prefix="appearance.entry."+target.entry.text();
    if(property==prefix+".color" || property==appearance_compositing_property(target.entry,"opacity"))return true;
    if(const auto component=parse_color_component_property(property);component && component->color_property==prefix+".color")return true;
    const auto stroke=prefix+".stroke.";
    if(!property.starts_with(stroke))return false;
    const auto field=property.substr(stroke.size());
    return field=="stroke_width" || field.starts_with("brush_") || field.starts_with("brush.");
  };
  Document candidate=doc();
  auto& tracks=candidate.mutable_animation_tracks();
  std::vector<std::string> properties;
  for(const auto* document:{&source,&preview})for(const auto& track:document->container_animation_tracks())
    if(track.owner==target.target.id && brush_property(track.property) && std::ranges::find(properties,track.property)==properties.end())
      properties.push_back(track.property);
  for(const auto& property:properties) {
    const auto* old=source.find_container_animation_track(target.target.id,property);
    const auto* last=preview.find_container_animation_track(target.target.id,property);
    const auto* now=doc().find_container_animation_track(target.target.id,property);
    const auto same=[](const auto* a,const auto* b){return (!a && !b) || (a && b && *a==*b);};
    if(same(old,last) || !same(now,last))continue;
    std::erase_if(tracks,[&](const auto& track){return track.owner==target.target.id && track.property==property;});
    if(old)tracks.push_back(*old);
  }
  auto* entries=candidate.appearance.mutable_appearance_entries(target.target);
  *std::ranges::find(*entries,target.entry,&AppearanceEntry::id)=std::move(restored);
  if(!candidate.finite())return false;
  if(candidate==doc())return true;
  candidate.mark_changed(target.target.kind==AppearanceOwnerKind::base ? std::vector<Uuid>{target.target.id} :
      candidate.appearance.style_owners(target.target.id),false);
  doc()=std::move(candidate);return true;
}
