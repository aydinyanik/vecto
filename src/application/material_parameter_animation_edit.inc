// Candidate already contains the requested static patch. Extract addressed keys
// through the same table as sampling, then restore active fields to base intent.
bool key_material_patch(Document& candidate,const Document& source,
    const std::vector<AppearanceEntrySelection>& entries,const MaterialProperties& p,
    bool auto_key,std::int32_t frame,AnimationInterpolation interpolation,bool path=false) {
  if(!material_animation_patch_present(p) && !(path && (p.path_mode || p.path_reverse || p.path_enabled))) return true;
  std::vector<AnimationSample> keys;
  std::unordered_set<std::string> seen;
  for(const auto& entry:entries) {
    if(!seen.insert(entry.target.id.text()+"."+entry.entry.text()).second) continue;
    const auto property_for=[&](std::string_view field) {
      return path ? path_material_animation_property(entry.entry,field) : material_animation_property(entry.entry,field);
    };
    auto address=property_for({});
    auto field=std::string_view(address),base_field=field;
    const auto stage=[&](auto* material,const auto* base) {
      if(!base || !material) return false;
      using Material=std::remove_cvref_t<decltype(*material)>;
      auto& m=*material;
#define FIELD(ID,MEMBER,PRESENT,VALUE,LOW,HIGH,SDF) \
      if(PRESENT) { \
        const auto property=property_for(ID); \
        if(!animation_component_editable(candidate,{entry.target.id,property})) return false; \
        const auto* track=candidate.find_base_animation_track(entry.target.id,property); \
        if(track ? track->enabled : auto_key) { \
          keys.push_back({{},entry.target.id,property,material_animation_value(m.MEMBER)}); \
          m.MEMBER=base->MEMBER; \
        } \
      }
      if constexpr(std::is_same_v<Material,PathLengthMaterialIntent>) {
#include "vecto/core/path_material_animation_fields.inc"
        return valid_path_length_material(m);
      } else {
#include "vecto/core/material_animation_fields.inc"
        // A keyed switch to Freeform keeps the earlier type's mapping: the companions
        // the static setter resets for Freeform are not authored intent (CORE-036).
        if(p.type==FillMaterialType::freeform_gradient && !p.mapping_space && !p.mapping_transform &&
           m.type==base->type) {
          m.mapping_space=base->mapping_space;
          m.mapping_transform=base->mapping_transform;
        }
        m.type_discriminator=std::string(fill_material_type_name(m.type));
        return valid_fill_material(m);
      }
#undef FIELD
    };
    if(path) {
      auto* material=mutable_path_material_animation_target(candidate,entry.target.id,field);
      const auto* base=path_material_animation_target(source,entry.target.id,base_field);
      // Creation establishes new base intent; it is not sampled data to restore.
      if(!stage(material,base ? base : material)) return false;
    } else if(!stage(mutable_material_animation_target(candidate,entry.target.id,field),
        material_animation_target(source,entry.target.id,base_field))) return false;
  }
  for(const auto& key:keys) if(!candidate.upsert_animation_key(key.owner,key.property,frame,key.value,interpolation)) return false;
  return true;
}
