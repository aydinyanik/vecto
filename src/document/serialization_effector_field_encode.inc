#include "serialization_sound_encode.inc"
  for (const auto& effector : document.effectors_) {
    write_common("effector", effector);
    // The output channels and kind settings are fields of the Effector record.
    stream << ",\n        \"effector.kind\": \"" << effector_kind_name(effector.kind) << '"'
           << ",\n        \"effector.legacy_density\": " << decimal(effector.channels.legacy_density);
    write_children(effector.children);
    stream << "]"
           << ",\n      \"field_assignments\": ";
    write_field_assignments(stream, document, effector.id, effector.fields);
    stream << ",\n      \"step_remap\": ";
    write_profile(stream, document, effector.id, "profile.step-remap.point.*.", {}, effector.step_progress_remap);
    // The stored outputs are the Effector's text output record.
    if (effector.kind == EffectorKind::text) {
      stream << ",\n      \"text_outputs\": "; write_text_outputs(stream, document, effector);
      stream << ",\n      \"text_selections\": [";
      for (std::size_t i = 0; i < effector.text_selections.size(); ++i) {
        if (i) stream << ',';
        const auto& ref = effector.text_selections[i];
        stream << "{\"owner\":\"" << ref.owner.text() << "\",\"key\":\"" << escaped(ref.key) << "\"}";
      }
      stream << ']';
    }
    if (effector.kind == EffectorKind::sound) write_sound(effector);
    if (effector.kind == EffectorKind::sampler) {
      stream << ",\n      \"sampler_remap\": ";
      write_profile(stream, document, effector.id, "profile.sampler-remap.point.*.", {}, effector.sampler_remap);
    }
    stream << ",\n      \"shader_noise\": ";
    write_owned_noise(stream, document, AuthoredRecord::node_noise, effector.id, effector.shader_noise,
                      "profile.shader-remap.point.*.");
    stream << "\n    }"; emitted_node = true;
  }
  for (const auto& field : document.fields_) {
    write_common("field", field);
    // The settings and references are fields of the Field record; the kind decides the structure.
    stream << ",\n        \"field.kind\": \"" << field_kind_name(field.kind) << '"';
    if (field.kind == FieldKind::depth_ai) {
      // An analysis input, so it is not an authored record.
      stream << ",\n        \"" << kFieldDepthAiModel << "\": \"" << field.depth_ai_model << '"';
    }
    if (field.kind == FieldKind::data_source || !field.data_source.source.empty() ||
        field.data_source.column != GraphDataColumn{}) {
      // Structural, like a Data Table node's source and column: not authored records.
      const auto& data = field.data_source;
      stream << ",\n        \"" << kFieldDataSourceSource << "\": \"" << escaped(data.source.text())
             << "\",\n        \"" << kFieldDataSourceColumn << "\": \"" << escaped(data.column.title)
             << "\",\n        \"" << kFieldDataSourceColumnPosition << "\": " << data.column.position;
    }
    if (field.kind == FieldKind::optical_flow) {
      // Analysis inputs are not animatable, so they are not authored records.
      const auto& analysis = field.optical_flow_analysis;
      stream << ",\n        \"" << kFieldOpticalFlowQuality << "\": \"" << optical_flow_name(analysis.quality)
             << "\",\n        \"" << kFieldOpticalFlowSmoothness << "\": " << decimal(analysis.smoothness)
             << ",\n        \"" << kFieldOpticalFlowResolution << "\": \"" << optical_flow_name(analysis.resolution)
             << "\",\n        \"" << kFieldOpticalFlowReferenceFrame << "\": " << analysis.reference_frame
             << ",\n        \"" << kFieldOpticalFlowDriftCorrection << "\": \"" << optical_flow_name(analysis.drift_correction) << '"';
    }
    write_children(field.children);
    stream << "],\n      \"field_assignments\": "; write_field_assignments(stream, document, field.id, field.fields);
    write_sound(field);
    stream << ",\n      \"remap\": ";
    write_profile(stream, document, field.id, "profile.remap.point.*.", {}, field.remap);
    stream << ",\n      \"along_remap\": ";
    write_profile(stream, document, field.id, "profile.along-remap.point.*.", {}, field.path_along_remap);
    stream << ",\n      \"noise\": ";
    write_owned_noise(stream, document, AuthoredRecord::node_noise, field.id, field.noise, "profile.noise-remap.point.*.");
    if (!field.object_sources.empty()) {
      stream << ",\n      \"object_sources\": [";
      for (std::size_t i = 0; i < field.object_sources.size(); ++i)
        stream << (i ? "," : "") << '"' << escaped(field.object_sources[i].text()) << '"';
      stream << ']';
    }
    for (const auto& [key, list] : {std::pair{"curvature_sources", &field.curvature_sources},
                                    std::pair{"curvature_occluders", &field.curvature_occluders},
                                    std::pair{"growth_sources", &field.growth_sources},
                                    std::pair{"growth_seeds", &field.growth_seeds},
                                    std::pair{"growth_bridges", &field.growth_bridges}}) {
      if (list->empty()) continue;
      stream << ",\n      \"" << key << "\": [";
      for (std::size_t i = 0; i < list->size(); ++i)
        stream << (i ? "," : "") << '"' << escaped((*list)[i].text()) << '"';
      stream << ']';
    }
    if (field.kind == FieldKind::paint || !field.paint_grid.empty() || field.paint_blur) {
      stream << ",\n      \"paint_tiles\": ";
      write_paint_field_tiles(stream, field.paint_grid, "        ");
    }
    stream << "\n    }"; emitted_node = true;
  }
