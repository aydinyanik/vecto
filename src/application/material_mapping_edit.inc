// Changing coordinate systems is an axis edit: retain the displayed axis in
// canvas coordinates rather than interpreting its normalized size as pixels.
bool preserve_material_mapping_axis(Document& candidate,const Document& source,
    const Document& displayed,const EvaluatedScene& scene,const std::optional<Uuid>& primary,
    const std::vector<AppearanceEntrySelection>& entries,const MaterialProperties& properties,
    bool auto_key,std::int32_t frame,AnimationInterpolation interpolation,bool path=false) {
  if(!properties.mapping_space || properties.mapping_transform) return true;
  std::unordered_set<std::string> seen;
  for(const auto& selection:entries) {
    if(!seen.insert(selection.target.id.text()+"."+selection.entry.text()).second) continue;
    const auto property_for=[&](std::string_view field) {
      return path?path_material_animation_property(selection.entry,field):material_animation_property(selection.entry,field);
    };
    auto address=property_for({}); auto field=std::string_view(address);
    FillMaterialIntent old;
    if(path) {
      const auto* material=path_material_animation_target(displayed,selection.target.id,field);
      if(!material) return false;
      old=path_gradient_paint(*material);
    } else {
      const auto* material=material_animation_target(displayed,selection.target.id,field);
      if(!material) return false;
      old=*material;
    }
    if(old.mapping_space==*properties.mapping_space) continue;
    // Noise owns its separate canonical mapping selector; this field is dormant.
    if(old.type==FillMaterialType::noise || old.type==FillMaterialType::perlin_fbm ||
        old.type==FillMaterialType::worley) continue;
    const EvaluatedAppearanceEntry* evaluated=nullptr;
    for(const bool selected_only:{true,false}) {
      for(const auto& draw:scene.items) {
        if(selected_only && (!primary || (draw.owner!=*primary && draw.source!=*primary))) continue;
        const auto find=[&](const auto& program) {
          for(const auto& material:program) if(material.entry==selection.entry) {evaluated=&material; return;}
        };
        find(draw.appearance_program);
        if(!evaluated) for(const auto& style:draw.style_program) {find(style.entries); if(evaluated) break;}
        if(evaluated) break;
      }
      if(evaluated) break;
    }
    if(!evaluated) return false;
    const auto& bounds=evaluated->mapping_bounds;
    if(bounds.width==0 || bounds.height==0) return false;
    const AffineTransform object{1./bounds.width,0,0,-1./bounds.height,
        -bounds.x/bounds.width,(bounds.y+bounds.height)/bounds.height};
    const auto canvas=compose(AffineTransform{1,0,0,-1,0,0},evaluated->mapping_world);
    const auto next_inverse=inverse(*properties.mapping_space==MappingSpace::world?canvas:object);
    if(!next_inverse) return false;
    MaterialProperties axis;
    axis.mapping_transform=compose(old.mapping_transform,compose(
        old.mapping_space==MappingSpace::world?canvas:object,*next_inverse));
    if(!(path?candidate.appearance.set_path_gradient_properties({selection},axis):
        candidate.appearance.set_material_properties({selection},axis))) return false;
    const auto* space_track=source.find_base_animation_track(selection.target.id,property_for("mapping_space"));
    const bool keyed_space=space_track?space_track->enabled:auto_key;
    // A newly coupled axis track must retain its former value at the existing
    // space keys. The coordinate-system transition itself is discrete.
    if(keyed_space && space_track) for(const auto name:{"mapping_transform.a","mapping_transform.b","mapping_transform.c",
        "mapping_transform.d","mapping_transform.tx","mapping_transform.ty"}) {
      const auto property=property_for(name);
      if(source.find_base_animation_track(selection.target.id,property)) continue;
      const auto value=animation_base_value(source,selection.target.id,property);
      if(!value) return false;
      for(const auto& key:space_track->keys) if(key.frame!=frame &&
          !candidate.upsert_animation_key(selection.target.id,property,key.frame,*value,AnimationInterpolation::step)) return false;
    }
    if(!key_material_patch(candidate,source,{selection},axis,auto_key||keyed_space,frame,
        keyed_space?AnimationInterpolation::step:interpolation,path)) return false;
  }
  return true;
}
