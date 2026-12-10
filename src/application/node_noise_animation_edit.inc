// Included in property_editor.cpp's private namespace. Batch ordinary properties
// and keys together; never send sampled companion settings back to base intent.
struct NodeNoiseEdit {AnimationSample sample; bool keyed;};
bool stage_node_noise_edit(Document& candidate,const Document& displayed,const Uuid& owner,
    const PropertyEdit& edit,bool auto_key,std::vector<NodeNoiseEdit>& pending) {
  const auto field=node_noise_animation_field(edit.id);
  auto* base = mutable_node_noise_animation_target(candidate,owner);
  const auto* sampled=node_noise_animation_target(displayed,owner);
  if(!base || !sampled || !animation_component_editable(candidate,{owner,edit.id})) return false;
  auto requested=*sampled;
  for(const auto& prior:pending) if(prior.sample.owner==owner)
    if(!apply_noise_animation_value(requested,node_noise_animation_field(prior.sample.property),prior.sample.value)) return false;
  AnimationValue value;
  const bool converted=visit_noise_animation_field(requested,field,[&](const auto& member,double low,double high) {
    using T=std::remove_cvref_t<decltype(member)>;
    if constexpr(std::is_enum_v<T>) {
      const auto* text=std::get_if<std::string>(&edit.value);
      if(!text || !noise_animation_enum_value<T>(*text)) return false;
      value=*text;
    } else if constexpr(std::is_same_v<T,bool>) {
      const auto* boolean=std::get_if<bool>(&edit.value); if(!boolean) return false;
      value=*boolean;
    } else {
      const auto* number=std::get_if<double>(&edit.value); if(!number) return false;
      double next=edited_number(static_cast<double>(member),*number,edit.mode);
      if constexpr(std::is_integral_v<T>) next=std::round(next);
      if(!std::isfinite(next) || next<low || next>high) return false;
      if constexpr(std::is_integral_v<T>) value=static_cast<std::int64_t>(next);
      else value=next;
    }
    return true;
  });
  if(!converted || !apply_noise_animation_value(requested,field,value)) return false;
  normalize_sampled_noise(requested);
  if(!valid_scalar_noise_settings(requested)) return false;
  const auto* track=candidate.find_container_animation_track(owner,edit.id);
  const bool keyed=track ? track->enabled : auto_key;
  if(!keyed) {
    auto replacement=*base;
    if(!apply_noise_animation_value(replacement,field,value)) return false;
    if(field=="cellular_output" && replacement.cellular_output==ScalarNoiseCellularOutput::distance_to_edge)
      replacement.cellular_metric=ScalarNoiseCellularMetric::euclidean;
    if(!valid_scalar_noise_settings(replacement)) return false;
    *base=std::move(replacement);
  }
  pending.push_back({{{},owner,edit.id,std::move(value)},keyed});
  return true;
}
