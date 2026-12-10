ActionResult AppearanceCommands::set_material_properties(
    const std::vector<AppearanceEntrySelection>& entries,
    const MaterialProperties& properties, std::string label) {
  if(!editor_.session_.document_open) return failure("cannot edit a closed document");
  if (auto refusal = selected_layer_base_write_refusal(editor_.session_.document); !refusal.empty())
    return failure(std::move(refusal));
  Document candidate=editor_.session_.document;
  if(properties.noise || properties.noise_settings) {
    const auto result=prepare_material_noise_patch(candidate,editor_.session_.document,editor_.session.evaluated_document(),entries,
        properties,editor_.timeline_.auto_key,editor_.timeline_.current_frame,editor_.timeline_.default_interpolation);
    if(!result.ok) return result;
  } else if(!candidate.appearance.set_material_properties(entries,properties))
    return failure("material property edit was rejected without partial mutation");
  if(!preserve_material_mapping_axis(candidate,editor_.session_.document,editor_.session.evaluated_document(),editor_.evaluation_.evaluator().scene(),
      editor_.session_.selection.primary,entries,properties,editor_.timeline_.auto_key,editor_.timeline_.current_frame,editor_.timeline_.default_interpolation))
    return failure("Mapping space needs an invertible evaluated axis");
  if(!key_material_patch(candidate,editor_.session_.document,entries,properties,editor_.timeline_.auto_key,editor_.timeline_.current_frame,editor_.timeline_.default_interpolation))
    return failure("material animation edit rejected atomically");
  if(candidate==editor_.session_.document) return success();
  const auto before=editor_.session_.transaction ? std::optional<Snapshot>{} : std::optional<Snapshot>{editor_.snapshot()};
  std::vector<Uuid> owners; for(const auto& entry:entries) owners.push_back(entry.target.id);
  publish_component_edit(editor_.session_.document,std::move(candidate),owners);
  editor_.evaluation_.set_quality(editor_.session_.transaction ? EvaluationQuality::interactive : EvaluationQuality::preview);
  editor_.evaluate();
  if(before) editor_.push_history(std::move(label),*before);
  return success();
}
