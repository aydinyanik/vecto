#include "noise_animation_edit.inc"

ActionResult prepare_material_noise_patch(Document& candidate, const Document& source,
    const Document& displayed_document, const std::vector<AppearanceEntrySelection>& entries,
    const MaterialProperties& properties, bool auto_key, double frame,
    AnimationInterpolation interpolation, bool path = false) {
  if(entries.empty() || (properties.noise && properties.noise_settings)) return failure("select compatible Noise materials");
  std::optional<std::vector<SplineProfilePoint>> primary_remap;
  std::vector<AppearanceEntrySelection> visited;
  for(const auto& selection:entries) {
    if(std::ranges::find(visited,selection)!=visited.end()) continue;
    visited.push_back(selection);
    const auto find=[&](const Document& doc)->const AppearanceEntry* {
      const auto* values=doc.appearance.appearance_entries(selection.target);
      if(!values) return nullptr;
      const auto it=std::ranges::find(*values,selection.entry,&AppearanceEntry::id);
      return it==values->end() ? nullptr : &*it;
    };
    const auto* original=find(source); const auto* displayed=find(displayed_document);
    if(!original || !displayed || (path ? original->kind!=AppearanceEntryKind::stroke ||
        !original->path_length_material || !displayed->path_length_material : original->kind!=AppearanceEntryKind::fill))
      return failure("Noise material is missing");
    if(!path && (original->material.type==FillMaterialType::perlin_fbm || original->material.type==FillMaterialType::worley) &&
        !candidate.appearance.set_material_properties({selection},properties)) return failure("legacy Noise upgrade rejected");
    const auto* staged=find(candidate);
    const auto base=path ? staged->path_length_material->noise : material_noise_settings(staged->material);
    const auto sampled=path ? displayed->path_length_material->noise : material_noise_settings(displayed->material);
    auto patch=properties.noise_settings;
    if(patch && patch->remap) {
      if(!primary_remap) primary_remap=sampled.remap;
      patch->remap=corresponding_profile_edit(*primary_remap,sampled.remap,*patch->remap,
          visited.size()==1,patch->remap_replace_values,true);
      if(!patch->remap) return failure("Different Noise point counts support endpoint edits or an explicit two-endpoint reset only");
    }
    ScalarNoiseSettings result;
    if(!prepare_noise_animation_edit(candidate,selection.target.id,material_noise_animation_property(selection.entry,{}),
        base,sampled,properties.noise,patch,auto_key,static_cast<std::int32_t>(frame),interpolation,result))
      return failure("Noise edit rejected: check locks, profile bounds, retained animated point IDs and coupled Output/Metric keys");
    auto next=properties; next.noise_settings.reset(); next.noise=std::move(result);
    if(!(path ? candidate.appearance.set_path_gradient_properties({selection},next) : candidate.appearance.set_material_properties({selection},next)))
      return failure("Noise edit rejected atomically");
  }
  return success();
}
