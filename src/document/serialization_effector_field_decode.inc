      } else if (type == "effector") {
        EffectorIntent value;
        if (!read_common(node, value) || !read_children(node, value.children)) return invalid(error);
        const auto* properties = node.member("properties");
        // The output channels and kind settings are fields of the Effector record.
        std::string kind;
        if (!read_string(*properties, "effector.kind", kind, error) ||
            !read_number(*properties, "effector.legacy_density", value.channels.legacy_density, error))
          return invalid(error);
        const auto parsed_kind = parse_effector_kind(kind);
        if (!parsed_kind) return invalid("effector kind is invalid");
        value.kind = *parsed_kind;
        // The stored outputs are the Effector's text output record.
        if (value.kind == EffectorKind::text) {
          const auto* outputs = node.member("text_outputs");
          const auto* sets = node.member("text_selections");
          if (!outputs || outputs->kind != Json::Kind::object || !sets || sets->kind != Json::Kind::array)
            return invalid("invalid Text Effector");
          records.push_back({AuthoredRecord::text_output, value.id, {}, outputs});
          for (const auto& item : sets->array) {
            SelectionSetRef ref;
            if (!read_string(item, "owner", ref.owner, error) || !read_string(item, "key", ref.key, error)) return invalid(error);
            value.text_selections.push_back(std::move(ref));
          }
        }
        if (value.kind == EffectorKind::sound) {
#include "serialization_sound_decode.inc"
        }
        if (!read_field_assignments(node.member("field_assignments"),
                                    value.fields, value.id))
          return invalid(error);
        if (value.kind == EffectorKind::sampler &&
            !read_record_profile(node.member("sampler_remap"), value.sampler_remap, value.id,
                                 "profile.sampler-remap.point.*.")) return invalid(error);
        if (!read_record_profile(node.member("step_remap"), value.step_progress_remap, value.id,
                                 "profile.step-remap.point.*.") ||
            !read_owned_noise(node.member("shader_noise"), value.shader_noise, AuthoredRecord::node_noise, value.id,
                              "profile.shader-remap.point.*.")) return invalid(error);
        decoded.append(decoded.effectors_, std::move(value));
      } else if (type == "field") {
        FieldIntent value;
        if (!read_common(node, value) || !read_children(node, value.children)) return invalid(error);
        {
#include "serialization_sound_decode.inc"
        }
        const auto* properties = node.member("properties");
        // The settings and references are fields of the Field record.
        std::string kind;
        if (!read_string(*properties, "field.kind", kind, error)) return invalid(error);
        const auto parsed_kind = parse_field_kind(kind);
        if (!parsed_kind) return invalid("field kind is invalid");
        value.kind = *parsed_kind;
        if (value.kind == FieldKind::depth_ai) {
          if (!read_string(*properties, kFieldDepthAiModel, value.depth_ai_model, error)) return invalid(error);
          if (!valid_depth_ai_model_id(value.depth_ai_model)) return invalid("depth model id is invalid");
        }
        // Data Source Field (DATA-002a): optional, so earlier Fields decode without it.
        if (properties->member(kFieldDataSourceSource)) {
          auto& data = value.data_source;
          double position = -1;
          if (!read_string(*properties, kFieldDataSourceSource, data.source, error) ||
              !read_string(*properties, kFieldDataSourceColumn, data.column.title, error) ||
              !read_number(*properties, kFieldDataSourceColumnPosition, position, error))
            return invalid(error);
          if (position < -1 || position > kDataSourceFieldRowLimit || std::floor(position) != position)
            return invalid("data source column position is invalid");
          data.column.position = static_cast<std::int32_t>(position);
        }
        if (value.kind == FieldKind::optical_flow) {
          std::string quality, resolution, drift;
          double reference{};
          if (!read_number(*properties, kFieldOpticalFlowReferenceFrame, reference, error) ||
              reference < 0 || reference > kMaxOpticalFlowReferenceFrame || std::floor(reference) != reference)
            return invalid(error.empty() ? "optical flow reference frame is invalid" : error);
          value.optical_flow_analysis.reference_frame = static_cast<std::uint32_t>(reference);
          if (!read_string(*properties, kFieldOpticalFlowQuality, quality, error) ||
              !read_number(*properties, kFieldOpticalFlowSmoothness, value.optical_flow_analysis.smoothness, error) ||
              !read_string(*properties, kFieldOpticalFlowResolution, resolution, error) ||
              !read_string(*properties, kFieldOpticalFlowDriftCorrection, drift, error)) return invalid(error);
          const auto parsed_drift = parse_optical_flow<OpticalFlowDriftCorrection>(drift);
          if (!parsed_drift) return invalid("optical flow drift correction is invalid");
          value.optical_flow_analysis.drift_correction = *parsed_drift;
          const auto parsed_quality = parse_optical_flow<OpticalFlowQuality>(quality);
          const auto parsed_resolution = parse_optical_flow<OpticalFlowResolution>(resolution);
          if (!parsed_quality || !parsed_resolution) return invalid("optical flow analysis settings are invalid");
          value.optical_flow_analysis.quality = *parsed_quality;
          value.optical_flow_analysis.resolution = *parsed_resolution;
        }
        if (!read_field_assignments(node.member("field_assignments"), value.fields, value.id)) return invalid(error);
        if (const auto* sources = node.member("object_sources")) {
          if (sources->kind != Json::Kind::array || sources->array.size() > kMaxObjectFieldObjects)
            return invalid("invalid Object Field objects");
          for (const auto& source : sources->array) {
            if (source.kind != Json::Kind::string || !is_uuid_v7(source.string)) return invalid("invalid Object Field object");
            value.object_sources.emplace_back(source.string);
          }
        }
        for (const auto& [key, list] : {std::pair{"curvature_sources", &value.curvature_sources},
                                        std::pair{"curvature_occluders", &value.curvature_occluders},
                                        std::pair{"growth_sources", &value.growth_sources},
                                        std::pair{"growth_seeds", &value.growth_seeds},
                                        std::pair{"growth_bridges", &value.growth_bridges}}) {
          const auto* entries = node.member(key);
          if (!entries) continue;
          if (entries->kind != Json::Kind::array || entries->array.size() > kMaxObjectFieldObjects)
            return invalid("invalid Field object list");
          for (const auto& entry : entries->array) {
            if (entry.kind != Json::Kind::string || !is_uuid_v7(entry.string)) return invalid("invalid Field object list entry");
            list->emplace_back(entry.string);
          }
        }
        if (const auto* tiles = node.member("paint_tiles"))
          if (const auto problem = read_paint_field_tiles(*tiles, value.paint_grid)) return invalid(*problem);
        if (!read_record_profile(node.member("remap"), value.remap, value.id, "profile.remap.point.*.") ||
            !read_record_profile(node.member("along_remap"), value.path_along_remap, value.id,
                                 "profile.along-remap.point.*.") ||
            !read_owned_noise(node.member("noise"), value.noise, AuthoredRecord::node_noise, value.id,
                              "profile.noise-remap.point.*."))
          return invalid(error.empty() ? "field intent is invalid" : error);
        decoded.append(decoded.fields_, std::move(value));
