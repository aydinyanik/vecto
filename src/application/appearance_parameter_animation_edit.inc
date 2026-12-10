// Shared staging for Stroke-specific and common appearance parameters.
bool prepare_appearance_parameter_animation(Document& candidate,const Document& source,
    const std::vector<AppearanceEntrySelection>& selections,const AppearanceProperties& properties,
    bool auto_key,std::int32_t frame,AnimationInterpolation interpolation) {
  if(!has_stroke_animation_patch(properties) && !has_appearance_compositing_patch(properties) && !properties.enabled && !properties.color && !properties.brush_secondary_color) return true;
  std::vector<AnimationSample> keys;
  std::vector<AppearanceEntrySelection> seen;
  for(const auto& selection:selections) {
    if(std::ranges::find(seen,selection)!=seen.end()) continue;
    seen.push_back(selection);
    auto* entries=candidate.appearance.mutable_appearance_entries(selection.target);
    const auto* originals=source.appearance.appearance_entries(selection.target);
    if(!entries || !originals) return false;
    const auto found=std::ranges::find(*entries,selection.entry,&AppearanceEntry::id);
    const auto old=std::ranges::find(*originals,selection.entry,&AppearanceEntry::id);
    if(found==entries->end() || old==originals->end()) return false;
    auto& entry=*found;
    if(properties.color) {
      const auto property="appearance.entry."+entry.id.text()+".color";
      if(!animation_component_editable(candidate,{selection.target.id,property}))return false;
      const auto* track=candidate.find_container_animation_track(selection.target.id,property);
      if(track ? track->enabled : auto_key) {
        keys.push_back({{},selection.target.id,property,entry.color});entry.color=old->color;
      }
    }
    if(properties.brush_secondary_color && entry.kind==AppearanceEntryKind::stroke) {
      const auto property=stroke_animation_property(entry.id,"brush_secondary_color");
      if(!animation_component_editable(candidate,{selection.target.id,property}))return false;
      const auto* track=candidate.find_container_animation_track(selection.target.id,property);
      if(track ? track->enabled : auto_key) {
        keys.push_back({{},selection.target.id,property,entry.brush_secondary_color});
        entry.brush_secondary_color=old->brush_secondary_color;
      }
    }
    // Enabling must not replace an actively animated zero-width base with an
    // incidental static default. The width track still controls visibility.
    if(entry.kind==AppearanceEntryKind::stroke && properties.enabled && !properties.stroke_width) {
      const auto* track=source.find_container_animation_track(selection.target.id,stroke_animation_property(entry.id,"stroke_width"));
      if(track && track->enabled) entry.stroke_width=old->stroke_width;
    }
#define ENTRY_FIELD(MEMBER,ADDRESS,ENCODE) \
    if(properties.MEMBER) { \
      const auto property=ADDRESS(entry.id,#MEMBER); \
      if(!animation_component_editable(candidate,{selection.target.id,property})) return false; \
      const auto* track=candidate.find_container_animation_track(selection.target.id,property); \
      if(track ? track->enabled : auto_key) { \
        keys.push_back({{},selection.target.id,property,ENCODE(entry.MEMBER)}); \
        entry.MEMBER=old->MEMBER; \
      } \
    }
#define STROKE_FIELD(MEMBER,LOW,HIGH) ENTRY_FIELD(MEMBER,stroke_animation_property,stroke_animation_value)
#include "vecto/core/stroke_animation_fields.inc"
#undef STROKE_FIELD
#define APPEARANCE_FIELD(MEMBER,LOW,HIGH) ENTRY_FIELD(MEMBER,appearance_compositing_property,appearance_compositing_value)
#include "vecto/core/appearance_compositing_animation_fields.inc"
#undef APPEARANCE_FIELD
#undef ENTRY_FIELD
    if (properties.brush_behavior || !properties.brush_edits.empty()) {
      bool valid = true;
      for_each_brush_component(entry.brush_behavior.get(), [&](const std::string& field, const BrushComponentValue& value) {
        const bool touched = properties.brush_behavior.has_value() || std::ranges::any_of(properties.brush_edits,
            [&](const auto& edit) { return edit.field == field; });
        if (!touched || !brush_component_animatable(field)) return;
        std::optional<BrushComponentValue> original;
        visit_brush_component(old->brush_behavior.get(), field, [&](const auto& member, double, double) {
          original = brush_component_value(member); return true;
        });
        // New texture topology establishes base intent. Existing component edits
        // use the exact same active/Auto Key route as scalar Stroke properties.
        if (!original || (properties.brush_behavior && *original == value)) return;
        const auto property = stroke_animation_property(entry.id, field);
        if (!animation_component_editable(candidate, {selection.target.id, property})) { valid = false; return; }
        const auto* track = candidate.find_container_animation_track(selection.target.id, property);
        if (track ? track->enabled : auto_key) {
          visit_brush_component(entry.brush_behavior.get(),field,[&](const auto& member,double,double) {
            keys.push_back({{},selection.target.id,property,stroke_animation_value(member)});return true;
          });
          valid &= apply_brush_edit(entry.brush_behavior.write(), {field, *original});
        }
      });
      if (!valid) return false;
    }
  }
  for(const auto& key:keys) if(!candidate.upsert_animation_key(key.owner,key.property,frame,key.value,
      (std::holds_alternative<std::string>(key.value) || std::holds_alternative<bool>(key.value) ||
       std::holds_alternative<std::int64_t>(key.value)) ? AnimationInterpolation::step : interpolation)) return false;
  return true;
}
