#include "sound_property_edit.inc"
      if (const auto* effector_source = candidate.find_effector(id)) {
        const auto sampler_base = *effector_source;
        auto effector = *effector_source;
        const auto channel_number = [&](double base, double value) {
          const auto* track = session_.document.find_container_animation_track(id, edit.id);
          if (animated_effector_kind(effector.kind) && track && track->enabled) {
            const auto sampled = animation_base_value(session.evaluated_document(), id, edit.id);
            if (sampled) {
              if (const auto* number = std::get_if<double>(&*sampled)) base = *number;
              if (const auto* integer = std::get_if<std::int64_t>(&*sampled)) base = static_cast<double>(*integer);
            }
          }
          return edited_number(base, value, edit.mode);
        };
        const auto number = [&]() -> std::optional<double> {
          const auto* value = std::get_if<double>(&edit.value);
          return value && is_finite(*value) ? std::optional<double>{*value} : std::nullopt;
        };
        const auto boolean = std::get_if<bool>(&edit.value);
        const auto text_value = std::get_if<std::string>(&edit.value);
        if (edit.id.starts_with("effector.text.")) {
          auto next = text_effector_value(effector, edit.id);
          if (!next) return failure("Unknown Text Effector property");
          if (const auto* base = std::get_if<double>(&*next)) {
            const auto n = number(); if (!n) return failure("Text output requires a number");
            *next = channel_number(*base, *n);
          } else if (boolean) *next = *boolean;
          else if (text_value) *next = *text_value;
          else if (const auto* color = std::get_if<Color>(&edit.value)) *next = *color;
          else return failure("Invalid Text output value");
          if (!valid_text_effector_value(edit.id, *next)) return failure("Text output is out of range");
          effector.text_outputs[edit.id] = std::move(*next);
        } else if(edit.id=="effector.value") {
          const auto n=number();if(!n)return failure("Value requires a number");
          effector.channels.value=channel_number(effector.channels.value,*n);
          if(!is_finite(effector.channels.value)||std::abs(effector.channels.value)>1)return failure("Value offset must be between -1 and 1");
        } else if(edit.id=="effector.use_value") {
          if(!boolean)return failure("Value influence requires a boolean");
          effector.use_value=*boolean;
        } else if (transform_property(edit.id)) {
          const auto value = number(); if (!value) return failure(edit.id + " requires a finite numeric value");
          double* target = edit.id == kTransformPositionX ? &effector.transform.position.x :
              edit.id == kTransformPositionY ? &effector.transform.position.y : edit.id == kTransformRotation ? &effector.transform.rotation :
              edit.id == kTransformScaleX ? &effector.transform.scale.x : edit.id == kTransformScaleY ? &effector.transform.scale.y :
              edit.id == kTransformOriginX ? &effector.transform.origin.x : &effector.transform.origin.y;
          *target = edited_number(*target, *value, edit.mode); effector.transform.affine.reset();
        } else if (edit.id == kNodeVisibility) {
          const auto* value = std::get_if<Visibility>(&edit.value); if (!value) return failure("visibility requires a tri-state value"); effector.visibility = *value;
        } else if (edit.id == kNodeEnabled) { if (!boolean) return failure("enabled requires a boolean"); effector.enabled = *boolean;
        } else if (edit.id == kEffectorPositionEnabled) { if (!boolean) return failure("channel requires a boolean"); effector.position_enabled = *boolean;
        } else if (edit.id == kEffectorRotationEnabled) { if (!boolean) return failure("channel requires a boolean"); effector.rotation_enabled = *boolean;
        } else if (edit.id == kEffectorScaleEnabled) { if (!boolean) return failure("channel requires a boolean"); effector.scale_enabled = *boolean;
        } else if (edit.id == kEffectorUniformScale) { if (!boolean) return failure("uniform scale requires a boolean"); effector.uniform_scale = *boolean;
        } else if (edit.id == kEffectorWrapAlong) { if (!boolean) return failure("wrap requires a boolean"); effector.wrap_along = *boolean;
        } else if (edit.id == kEffectorWrapAcross) { if (!boolean) return failure("wrap requires a boolean"); effector.wrap_across = *boolean;
        } else if (edit.id == kEffectorLoopPhase) { if (!boolean) return failure("loop requires a boolean"); (effector.kind == EffectorKind::shader ? effector.shader_loop_phase : effector.random_loop_phase) = *boolean;
        } else if (edit.id == kEffectorSplineLoop) { if (!boolean) return failure("loop requires a boolean"); effector.spline_loop = *boolean;
        } else if (edit.id == kEffectorSplineReverse) { if (!boolean) return failure("reverse requires a boolean"); effector.spline_reverse = *boolean;
        } else if (edit.id == kEffectorTransformSpace) { const auto parsed = text_value ? parse_generated_member_transform_space(*text_value) : std::nullopt; if (!parsed) return failure("transform space is invalid"); effector.transform_space = *parsed;
        } else if (edit.id == kEffectorTargetAxis) { const auto parsed = text_value ? parse_effector_aim_axis(*text_value) : std::nullopt; if (!parsed) return failure("aim axis is invalid"); effector.target_axis = *parsed;
        } else if (edit.id == kEffectorSplineOrientation) { const auto parsed = text_value ? parse_spline_effector_orientation(*text_value) : std::nullopt; if (!parsed) return failure("spline orientation is invalid"); effector.spline_orientation = *parsed;
        } else if (edit.id == kEffectorSplineSingle) { const auto parsed = text_value ? parse_spline_single_copy(*text_value) : std::nullopt; if (!parsed) return failure("single-copy position is invalid"); effector.spline_single_copy_position = *parsed;
        } else if (edit.id == "effector.sampler.output") {
          const auto parsed = text_value ? parse_sampler_output(*text_value) : std::nullopt;
          if (!parsed) return failure("Sampler output is invalid");
          effector.sampler_output = *parsed;
        } else if (edit.id == "effector.sampler.channel") {
          const auto parsed = text_value ? parse_sampler_channel(*text_value) : std::nullopt;
          if (!parsed) return failure("Sample component is invalid");
          effector.sampler_channel = *parsed;
        } else if (edit.id == kEffectorTarget || edit.id == kEffectorSpline) {
          if (!text_value) return failure("reference requires an ID");
          std::optional<Uuid>& target = edit.id == kEffectorTarget ? effector.target_node_id : effector.spline_path_id;
          target = text_value->empty() ? std::nullopt : std::optional<Uuid>{Uuid{*text_value}};
        } else {
          const auto value = number(); if (!value) return failure(edit.id + " requires a finite numeric value"); double* target{};
          if (edit.id == kEffectorPositionX) target = &effector.channels.position.x; else if (edit.id == kEffectorPositionY) target = &effector.channels.position.y;
          else if (edit.id == kEffectorRotation) target = &effector.channels.rotation; else if (edit.id == kEffectorScaleX) target = &effector.channels.scale.x;
          else if (edit.id == kEffectorScaleY) target = &effector.channels.scale.y;
          else if (edit.id == kEffectorPositionZ) target = &effector.channels.position_z;
          else if (edit.id == kEffectorRotationX) target = &effector.channels.rotation_x;
          else if (edit.id == kEffectorRotationY) target = &effector.channels.rotation_y;
          else if (edit.id == kEffectorScaleZ) target = &effector.channels.scale_z;
          else if (edit.id == kEffectorSourceOffset) target = &effector.channels.source_offset;
          else if (edit.id == kEffectorDrawOrder) target = &effector.channels.draw_order;
          else if (edit.id == kEffectorTimeOffset) target = &effector.channels.time_offset; else if (edit.id == kEffectorOpacity) target = &effector.channels.opacity;
          else if (edit.id == kEffectorHue) target = &effector.channels.hue; else if (edit.id == kEffectorSaturation) target = &effector.channels.saturation;
          else if (edit.id == kEffectorLightness) target = &effector.channels.lightness; else if (edit.id == kEffectorPhase) target = effector.kind == EffectorKind::shader ? &effector.shader_phase : &effector.random_phase;
          else if (edit.id == kEffectorSpeed) target = &effector.random_speed;
          else if (edit.id == kEffectorStepStart) target = &effector.step_start; else if (edit.id == kEffectorStepEnd) target = &effector.step_end;
          else if (edit.id == kEffectorShaderSizeX) target = &effector.shader_size.x; else if (edit.id == kEffectorShaderSizeY) target = &effector.shader_size.y;
          else if (edit.id == kEffectorTargetX) target = &effector.target_point.x; else if (edit.id == kEffectorTargetY) target = &effector.target_point.y;
          else if (edit.id == kEffectorSplineStart) target = &effector.spline_start; else if (edit.id == kEffectorSplineEnd) target = &effector.spline_end;
          else if (edit.id == kEffectorSplineAlongOffset) target = &effector.spline_along_offset; else if (edit.id == kEffectorSplineNormalOffset) target = &effector.spline_normal_offset;
          else if (edit.id == kEffectorSplineOffsetVariation) target = &effector.spline_offset_variation; else if (edit.id == kEffectorSplineNormalVariation) target = &effector.spline_normal_offset_variation;
          if (edit.id == kEffectorSeed) { if (*value < INT32_MIN || *value > INT32_MAX) return failure("seed is out of range"); (effector.kind == EffectorKind::spline ? effector.spline_seed : effector.random_seed) = static_cast<std::int32_t>(std::llround(*value)); }
          else if (edit.id == kEffectorSplineContour) { if (*value < 0 || *value > UINT32_MAX) return failure("contour is out of range"); effector.spline_contour = static_cast<std::uint32_t>(std::llround(*value)); }
          else if (!target) return failure("unknown Effector property"); else *target = channel_number(*target, *value);
        }
        if (!candidate.replace_effector(id, std::move(effector))) return failure("Effector edit failed atomically");
        if (animated_effector_kind(sampler_base.kind) && edit.id.starts_with("effector.") &&
            animatable_property_type(candidate, id, edit.id)) {
          const auto* track = session_.document.find_container_animation_track(id, edit.id);
          if (track ? track->enabled : timeline_.auto_key) {
            if (!animation_component_editable(candidate, {id, edit.id}))
              return failure("Effector animation is locked");
            const auto value = animation_base_value(candidate, id, edit.id);
            if (!value || !candidate.replace_effector(id, sampler_base))
              return failure("Effector animation edit failed atomically");
            (sampler_base.kind == EffectorKind::text ? primitive_keys : blend_keys).push_back({{}, id, edit.id, *value});
          }
        }
      } else if (const auto* field_source = candidate.find_field(id)) {
        const auto field_base = *field_source;
        auto field = *field_source;
        const auto number = [&]() -> std::optional<double> { const auto* value = std::get_if<double>(&edit.value); return value && is_finite(*value) ? std::optional<double>{*value} : std::nullopt; };
        const auto boolean = std::get_if<bool>(&edit.value); const auto text_value = std::get_if<std::string>(&edit.value);
        const std::string_view list_prefix = edit.id.starts_with(kFieldObjectsPrefix) ? kFieldObjectsPrefix
            : edit.id.starts_with(kFieldCurvatureSourcesPrefix) ? kFieldCurvatureSourcesPrefix
            : edit.id.starts_with(kFieldCurvatureOccludersPrefix) ? kFieldCurvatureOccludersPrefix
            : edit.id.starts_with(kFieldGrowthSourcesPrefix) ? kFieldGrowthSourcesPrefix
            : edit.id.starts_with(kFieldGrowthSeedsPrefix) ? kFieldGrowthSeedsPrefix
            : edit.id.starts_with(kFieldGrowthBridgesPrefix) ? kFieldGrowthBridgesPrefix : std::string_view{};
        if (!list_prefix.empty()) {
          // Object lists (Object Field Objects, Curvature Sources/Occluders): add, per-entry
          // replace/remove, clear. One undo step per edit.
          const auto eligible_value = [&](const std::string& value) {
            if (!is_uuid_v7(value)) return false;
            const Uuid source{value};
            const auto* board = candidate.owning_artboard(source);
            return source != id && candidate.object_of(source) && candidate.transform_of(source) && board &&
                board == candidate.owning_artboard(id);
          };
          auto& sources = list_prefix == kFieldObjectsPrefix ? field.object_sources
              : list_prefix == kFieldCurvatureSourcesPrefix ? field.curvature_sources
              : list_prefix == kFieldCurvatureOccludersPrefix ? field.curvature_occluders
              : list_prefix == kFieldGrowthSourcesPrefix ? field.growth_sources
              : list_prefix == kFieldGrowthSeedsPrefix ? field.growth_seeds : field.growth_bridges;
          const auto action = std::string_view(edit.id).substr(list_prefix.size());
          if (action == "add") {
            if (!text_value || !eligible_value(*text_value)) return failure("Select an object on this artboard");
            if (std::ranges::find(sources, Uuid{*text_value}) == sources.end()) {
              if (sources.size() >= kMaxObjectFieldObjects) return failure("Field object list limit reached");
              sources.push_back(Uuid{*text_value});
            }
          } else if (action == "clear") {
            sources.clear();
          } else {
            const auto entry = object_field_source_entry(edit.id, list_prefix);
            if (!entry || !(edit.id.ends_with(".remove") || edit.id.ends_with(".source")))
              return failure("Invalid Field object entry edit");
            // A mixed selection edits only the Fields that hold the entry.
            const auto at = std::ranges::find(sources, *entry);
            if (edit.id.ends_with(".source") && (!text_value || (!text_value->empty() && !eligible_value(*text_value))))
              return failure("Select an object on this artboard");
            if (at != sources.end() &&
              (edit.id.ends_with(".remove") || *text_value != entry->text())) {
              if (edit.id.ends_with(".remove") || text_value->empty() || std::ranges::find(sources, Uuid{*text_value}) != sources.end())
                sources.erase(at);
              else *at = Uuid{*text_value};
            }
          }
        } else if (edit.id.starts_with("field.object.") || edit.id.starts_with("field.curvature.") ||
                   edit.id.starts_with("field.growth.") || edit.id.starts_with("field.path_data.")) {
          const auto keys = primitive_keys.size();
          const auto current = procedural_animation_base(field, edit.id);
          const auto next = current ? edited_procedural_animation_value(*current, edit, candidate, session, id, primitive_keys) : std::nullopt;
          if (!next || !apply_procedural_animation_value(field, edit.id, *next))
            return failure("Invalid Field parameter");
          // A base Attribute change carries along an untouched, unanimated input range.
          const auto suggested = object_field_suggested_range(field_base.object.attribute);
          if (edit.id == kFieldObjectAttribute && primitive_keys.size() == keys &&
              field.object.input_low == suggested.low && field.object.input_high == suggested.high &&
              !session_.document.find_container_animation_track(id, kFieldObjectInputLow) &&
              !session_.document.find_container_animation_track(id, kFieldObjectInputHigh)) {
            const auto range = object_field_suggested_range(field.object.attribute);
            field.object.input_low = range.low; field.object.input_high = range.high;
          }
          // Path Field Output and Component carry the range along the same way.
          const auto path_suggested = path_field_suggested_range(field_base.path_data.output, field_base.path_data.component);
          if ((edit.id == kFieldPathOutput || edit.id == kFieldPathComponent) && primitive_keys.size() == keys &&
              field.path_data.input_low == path_suggested.low && field.path_data.input_high == path_suggested.high &&
              !session_.document.find_container_animation_track(id, kFieldPathInputLow) &&
              !session_.document.find_container_animation_track(id, kFieldPathInputHigh)) {
            const auto range = path_field_suggested_range(field.path_data.output, field.path_data.component);
            field.path_data.input_low = range.low; field.path_data.input_high = range.high;
          }
        } else if (edit.id.starts_with("field.automata.")) {
          if (field.kind != FieldKind::automata_data || !number()) return failure("Invalid Automata Data parameter");
          const auto found = std::ranges::find(kAutomataResponseNumbers, edit.id, &AutomataNumber<AutomataResponseSettings>::id);
          if (found == std::end(kAutomataResponseNumbers)) return failure("Unknown Automata Data parameter");
          const double next = std::clamp(edited_number(field.automata.*found->member, *number(), edit.mode), found->minimum, found->maximum);
          field.automata.*found->member = found->discrete ? std::round(next) : next;
        } else if (edit.id == kFieldPointReference) {
          if (!text_value || !valid_procedural_reference(candidate, id, edit.id, AnimationValue{*text_value}))
            return failure("Select a point source, path or Particle System on this artboard");
          field.point_reference = text_value->empty() ? std::nullopt : std::optional<Uuid>{Uuid{*text_value}};
        } else if (edit.id == kFieldDataSourceSource) {
          // Structural, like a Data Table node's source: an edit always changes the base value.
          if (!text_value || (!text_value->empty() && !candidate.data.find(Uuid{*text_value})))
            return failure("Choose a Data Source of this document");
          field.data_source.source = text_value->empty() ? Uuid{} : Uuid{*text_value};
        } else if (edit.id == kFieldDataSourceColumn) {
          // The title wins; the position, from the loaded table, is the fallback after a rename.
          if (!text_value) return failure("Column Title requires a column title");
          field.data_source.column = {*text_value, -1};
          const auto* entry = session_.data_tables.find(field.data_source.source);
          if (entry && entry->table)
            if (const auto column = entry->table->column(*text_value))
              field.data_source.column.position = static_cast<std::int32_t>(*column);
        } else if (edit.id == kFieldDepthAiModel) {
          // An analysis input, not animatable: an edit always changes the base value.
          if (!text_value || !valid_depth_ai_model_id(*text_value)) return failure("Invalid depth model");
          field.depth_ai_model = *text_value;
        } else if (optical_flow_analysis_property(edit.id)) {
          // Analysis inputs are not animatable: an edit always changes the base value.
          auto& analysis = field.optical_flow_analysis;
          if (edit.id == kFieldOpticalFlowSmoothness) {
            const auto value = number(); if (!value) return failure("Smoothness requires a finite numeric value");
            analysis.smoothness = std::clamp(edited_number(analysis.smoothness, *value, edit.mode), 0.0, 1.0);
          } else if (edit.id == kFieldOpticalFlowReferenceFrame) {
            const auto value = number(); if (!value) return failure("Reference Frame requires a frame number");
            const auto next = std::round(edited_number(double(analysis.reference_frame), *value, edit.mode));
            analysis.reference_frame = static_cast<std::uint32_t>(std::clamp(next, 0.0, double(kMaxOpticalFlowReferenceFrame)));
          } else if (edit.id == kFieldOpticalFlowDriftCorrection) {
            const auto parsed = text_value ? parse_optical_flow<OpticalFlowDriftCorrection>(*text_value) : std::nullopt;
            if (!parsed) return failure("Invalid drift correction interval");
            analysis.drift_correction = *parsed;
          } else if (edit.id == kFieldOpticalFlowQuality) {
            const auto parsed = text_value ? parse_optical_flow<OpticalFlowQuality>(*text_value) : std::nullopt;
            if (!parsed) return failure("Invalid optical flow quality");
            analysis.quality = *parsed;
          } else {
            const auto parsed = text_value ? parse_optical_flow<OpticalFlowResolution>(*text_value) : std::nullopt;
            if (!parsed) return failure("Invalid analysis resolution");
            analysis.resolution = *parsed;
          }
        } else if (edit.id.starts_with("field.color_range.") || edit.id.starts_with("field.data_source.") || edit.id.starts_with("field.optical_flow.") || edit.id.starts_with("field.time.") || edit.id.starts_with("field.point.") || edit.id.starts_with("field.particle.") || edit.id == kFieldPathClosed) {
          const auto current = procedural_animation_base(field, edit.id);
          const auto next = current ? edited_procedural_animation_value(*current, edit, candidate, session, id, primitive_keys) : std::nullopt;
          if (!next || !apply_procedural_animation_value(field, edit.id, *next))
            return failure("Invalid Field parameter");
        } else if (transform_property(edit.id)) {
          const auto value = number(); if (!value) return failure(edit.id + " requires a finite numeric value");
          double* target = edit.id == kTransformPositionX ? &field.transform.position.x : edit.id == kTransformPositionY ? &field.transform.position.y : edit.id == kTransformRotation ? &field.transform.rotation : edit.id == kTransformScaleX ? &field.transform.scale.x : edit.id == kTransformScaleY ? &field.transform.scale.y : edit.id == kTransformOriginX ? &field.transform.origin.x : &field.transform.origin.y;
          *target = edited_number(*target, *value, edit.mode); field.transform.affine.reset();
        } else if (edit.id == kNodeVisibility) { const auto* value = std::get_if<Visibility>(&edit.value); if (!value) return failure("visibility requires a tri-state value"); field.visibility = *value;
        } else if (edit.id == kNodeEnabled) { if (!boolean) return failure("enabled requires a boolean"); field.enabled = *boolean;
        } else if (edit.id == kFieldInvert) { if (!boolean) return failure("invert requires a boolean"); field.invert = *boolean;
        } else if (edit.id == kFieldIndexSingleFull) { if (!boolean) return failure("single item requires a boolean"); field.index_single_full = *boolean;
        } else if (edit.id == kFieldIndexModulo) {
          const auto value = number(); if (!value) return failure("Modulo requires an integer");
          const auto next = edited_number(field.index_modulo, *value, edit.mode);
          if (!is_finite(next) || next < 0 || next > kMaxFieldIndexModulo || std::floor(next) != next)
            return failure("Modulo requires an integer from 0 to 1000000");
          field.index_modulo = static_cast<std::uint32_t>(next);
        } else if (edit.id == kFieldKind) {
          const auto parsed = text_value ? parse_field_kind(*text_value) : std::nullopt; if (!parsed) return failure("field kind is invalid");
          const double span = field.kind == FieldKind::radial ? std::max(field.size.x, field.size.y) : field.size.x;
          if (*parsed == FieldKind::radial || field.kind == FieldKind::radial || (field.kind == FieldKind::linear && (*parsed == FieldKind::ellipse || *parsed == FieldKind::rectangle || *parsed == FieldKind::noise))) field.size = {span, span};
          field.kind = *parsed;
        } else if (edit.id == kFieldImageReference) {
          if (!text_value || (!text_value->empty() && !is_image_field_source(candidate, Uuid{*text_value})))
            return failure("Select an Image, Paint Layer or Drawing Layer");
          field.image_reference = text_value->empty() ? std::nullopt : std::optional<Uuid>{Uuid{*text_value}};
        } else if (edit.id == kFieldIndexPopulation) {
          const auto population = text_value ? parse_index_field_population(*text_value) : std::nullopt;
          if (!population) return failure("Invalid Index Field population");
          field.index_population = *population;
        } else if (edit.id == kFieldImageChannel) {
          const auto channel = text_value ? parse_image_field_channel(*text_value) : std::nullopt;
          if (!channel) return failure("Invalid Image Field channel");
          field.image_channel = *channel;
        } else if (edit.id == kFieldPathReference) { if (!text_value) return failure("path reference requires an ID"); field.path_reference = text_value->empty() ? std::nullopt : std::optional<Uuid>{Uuid{*text_value}};
        } else {
          const auto value = number(); if (!value) return failure(edit.id + " requires a finite numeric value"); double* target{};
          if (edit.id == kFieldSizeX) target = &field.size.x; else if (edit.id == kFieldSizeY) target = &field.size.y; else if (edit.id == kFieldDepth) target = &field.depth; else if (edit.id == kFieldPathRadius) target = &field.path_radius;
          else if (edit.id == kFieldPathStart) target = &field.path_start; else if (edit.id == kFieldPathEnd) target = &field.path_end; else if (edit.id == kFieldPathOffset) target = &field.path_offset;
          else if (edit.id == kFieldPaintBlur) target = &field.paint_blur;
          if (edit.id == kFieldRandomSeed) { if (*value < INT32_MIN || *value > INT32_MAX) return failure("seed is out of range"); field.random_seed = static_cast<std::int32_t>(std::llround(*value)); }
          else if (!target) return failure("unknown Field property"); else {
            *target = edited_number(*target, *value, edit.mode);
            if (field.kind == FieldKind::radial &&
                (edit.id == kFieldSizeX || edit.id == kFieldSizeY))
              field.size = {*target, *target};
          }
        }
        if (!candidate.replace_field(id, std::move(field))) return failure("Field edit failed atomically");
        if (edit.id == kFieldKind || edit.id == kFieldInvert || edit.id == kFieldIndexSingleFull) {
          const auto* track = session_.document.find_container_animation_track(id, edit.id);
          if (track ? track->enabled : timeline_.auto_key) {
            if (!animation_component_editable(candidate, {id, edit.id}))
              return failure("Field animation is locked");
            const auto value = animation_base_value(candidate, id, edit.id);
            if (!value || !candidate.replace_field(id, field_base))
              return failure("Field animation edit failed atomically");
            blend_keys.push_back({{}, id, edit.id, *value});
          }
        }
      }
