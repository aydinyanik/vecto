      } else if (const auto *blend_source = candidate.find_blend(id)) {
        auto blend = *blend_source;
        if (transform_property(edit.id)) {
          const auto *value = std::get_if<double>(&edit.value);
          if (!value || !is_finite(*value))
            return failure(edit.id + " requires a finite numeric value");
          double *target =
              edit.id == kTransformPositionX   ? &blend.transform.position.x
              : edit.id == kTransformPositionY ? &blend.transform.position.y
              : edit.id == kTransformRotation  ? &blend.transform.rotation
              : edit.id == kTransformScaleX    ? &blend.transform.scale.x
              : edit.id == kTransformScaleY    ? &blend.transform.scale.y
              : edit.id == kTransformOriginX   ? &blend.transform.origin.x
                                               : &blend.transform.origin.y;
          *target = edited_number(*target, *value, edit.mode);
          blend.transform.affine.reset();
        } else if (edit.id == kBlendColorSpace) {
          const auto* value = std::get_if<std::string>(&edit.value);
          const auto mode = value ? parse_blend_color_space(*value) : std::nullopt;
          if (!mode) return failure("Blend color interpolation mode is invalid");
          const auto* track = candidate.find_container_animation_track(id, edit.id);
          if (track ? track->enabled : timeline_.auto_key) {
            if (!animation_component_editable(candidate, {id, edit.id}))
              return failure("Blend color interpolation animation is locked");
            blend_keys.push_back({{}, id, edit.id, *value});
          } else {
            blend.color_space = *mode;
          }
        } else if (edit.id == kBlendShapeSpline || edit.id == kBlendColorSpline) {
          const auto* value = std::get_if<std::string>(&edit.value);
          const auto mode = value ? parse_blend_spline(*value) : std::nullopt;
          if (!mode) return failure("Blend spline mode is invalid");
          const auto* track = candidate.find_container_animation_track(id, edit.id);
          if (track ? track->enabled : timeline_.auto_key) {
            if (!animation_component_editable(candidate, {id, edit.id}))
              return failure("Blend spline animation is locked");
            blend_keys.push_back({{}, id, edit.id, *value});
          } else {
            (edit.id == kBlendShapeSpline ? blend.shape_spline : blend.color_spline) = *mode;
          }
        } else if (edit.id == kBlendDrawOrder) {
          const auto* value = std::get_if<std::string>(&edit.value);
          const auto order = value ? parse_generated_draw_order(*value) : std::nullopt;
          if (!order) return failure("Blend draw order is invalid");
          const auto* track = candidate.find_container_animation_track(id, edit.id);
          if (track ? track->enabled : timeline_.auto_key) {
            if (!animation_component_editable(candidate, {id, edit.id}))
              return failure("Blend draw order animation is locked");
            blend_keys.push_back({{}, id, edit.id, *value});
          } else {
            blend.draw_order = *order;
          }
        } else if (edit.id == kBlendDrawOrderSeed) {
          const auto seed = edited_draw_order_seed(blend.draw_order_seed, edit);
          if (!seed) return failure("Blend Order Seed must be an integer from 0 to 2147483647");
          blend.draw_order_seed = *seed;
        } else if (edit.id == kBlendSpacingMode) {
          const auto* value = std::get_if<std::string>(&edit.value);
          if (!value) return failure("Blend spacing mode requires text");
          const auto mode = parse_blend_spacing(*value);
          if (!mode) return failure("Blend spacing mode is invalid");
          const auto* track = candidate.find_container_animation_track(id, edit.id);
          if (track ? track->enabled : timeline_.auto_key) {
            if (!animation_component_editable(candidate, {id, edit.id}))
              return failure("Blend spacing animation is locked");
            blend_keys.push_back({{}, id, edit.id, *value});
          } else {
            blend.spacing_mode = *mode;
          }
        } else if (edit.id == kBlendIntermediateCount) {
          const auto* value = std::get_if<double>(&edit.value);
          if (!value || !is_finite(*value))
            return failure("Blend steps require a finite integer");
          const double next = edited_number(
              static_cast<double>(blend.intermediate_count), *value, edit.mode);
          if (next < 0.0 || next > 998.0 || std::floor(next) != next)
            return failure("Blend steps must be an integer from 0 to 998");
          blend.intermediate_count = static_cast<std::uint32_t>(next);
        } else if (edit.id == kBlendDistance) {
          const auto* value = std::get_if<double>(&edit.value);
          if (!value || !is_finite(*value))
            return failure("Blend distance requires a finite number");
          const double next = edited_number(blend.distance, *value, edit.mode);
          if (next < 0.000001 || next > 1000000.0)
            return failure("Blend distance must be greater than zero");
          blend.distance = next;
        } else if (edit.id == kBlendRangeStart || edit.id == kBlendRangeEnd ||
                   edit.id == kBlendRangeOffset) {
          const auto* value = std::get_if<double>(&edit.value);
          if (!value || !is_finite(*value))
            return failure("Blend range requires a finite number");
          const auto range_member = [&](auto& recipe) -> auto& {
            return edit.id == kBlendRangeStart ? recipe.range_start
                : edit.id == kBlendRangeEnd ? recipe.range_end : recipe.range_offset;
          };
          double& member = range_member(blend);
          // Relative edits start at the displayed value of an animated window.
          const auto* animated = candidate.find_container_animation_track(id, edit.id)
              ? session.evaluated_document().find_blend(id) : nullptr;
          const double next = edited_number(animated ? range_member(*animated) : member,
                                            *value, edit.mode);
          const bool offset = edit.id == kBlendRangeOffset;
          if (offset ? std::abs(next) > kBlendRangeOffsetLimit : next < 0.0 || next > 1.0)
            return failure(offset ? "Blend Offset is out of range"
                                  : "Blend Start and End must be from 0 to 1");
          const auto* track = candidate.find_container_animation_track(id, edit.id);
          if (track ? track->enabled : timeline_.auto_key) {
            if (!animation_component_editable(candidate, {id, edit.id}))
              return failure("Blend range animation is locked");
            primitive_keys.push_back({{}, id, edit.id, next});
          } else {
            member = next;
          }
        } else if (edit.id == kBlendAlign) {
          const auto* value = std::get_if<std::string>(&edit.value);
          const auto align = value ? parse_blend_alignment(*value) : std::nullopt;
          if (!align)
            return failure("Blend alignment must be page or path");
          if (*align == BlendAlign::path && !blend.spine)
            return failure("Path alignment requires a Blend spine");
          const auto* track = candidate.find_container_animation_track(id, edit.id);
          if (track ? track->enabled : timeline_.auto_key) {
            if (!animation_component_editable(candidate, {id, edit.id}))
              return failure("Blend alignment animation is locked");
            blend_keys.push_back({{}, id, edit.id, *value});
          } else {
            blend.align = *align;
          }
        } else if (edit.id == kBlendSpine) {
          const auto* value = std::get_if<std::string>(&edit.value);
          if (!value) return failure("Blend spine requires an object ID");
          if (value->empty()) {
            blend.spine.reset();
            blend.align = BlendAlign::page;
          } else {
            const Uuid target_id{*value};
            if (!is_curve_reference_source(candidate,target_id) || target_id==blend.id)
              return failure("Blend spine must reference an independent evaluated curve");
            auto cursor = candidate.parent_of(target_id);
            while (cursor) {
              if (*cursor == blend.id)
                return failure("Blend spine cannot be inside its Blend");
              cursor = candidate.parent_of(*cursor);
            }
            blend.spine = target_id;
          }
        } else if (edit.id == kBlendReverseSpine ||
                   edit.id == kBlendReverseStacking ||
                   edit.id == kBlendCombineEffects || edit.id == kBlendLongestHueRoute ||
                   edit.id == kBlendRangeMapFull || edit.id == kBlendRangeWrap) {
          const auto* value = std::get_if<bool>(&edit.value);
          if (!value) return failure("Blend option requires a boolean");
          const auto* track = candidate.find_container_animation_track(id, edit.id);
          if (track ? track->enabled : timeline_.auto_key) {
            if (!animation_component_editable(candidate, {id, edit.id}))
              return failure("Blend option animation is locked");
            blend_keys.push_back({{}, id, edit.id, *value});
          } else {
            (edit.id == kBlendReverseSpine ? blend.reverse_spine
                 : edit.id == kBlendReverseStacking ? blend.reverse_stacking
                 : edit.id == kBlendCombineEffects ? blend.combine_effects
                 : edit.id == kBlendRangeMapFull ? blend.range_map_full
                 : edit.id == kBlendRangeWrap ? blend.range_wrap
                                                   : blend.longest_hue_route) = *value;
          }
        } else if (edit.id == kBlendReverseA || edit.id == kBlendReverseB) {
          const auto* value = std::get_if<bool>(&edit.value);
          if (!value) return failure("Blend reverse requires a Boolean value");
          auto reversed = blend;
          if (!set_blend_source_reversal(candidate, reversed, edit.id == kBlendReverseA, *value))
            return failure("Blend stable correspondence is stale");
          const auto* track = candidate.find_container_animation_track(id, edit.id);
          if (track ? track->enabled : timeline_.auto_key) {
            if (!animation_component_editable(candidate, {id, edit.id}))
              return failure("Blend reverse animation is locked");
            blend_keys.push_back({{}, id, edit.id, *value});
          } else {
            blend = std::move(reversed);
          }
        } else if (edit.id == kNodeEnabled) {
          const auto* value = std::get_if<bool>(&edit.value);
          if (!value) return failure("Blend enabled state requires a Boolean value");
          blend.enabled = *value;
        } else if (edit.id == kNodeVisibility) {
          const auto* value = std::get_if<Visibility>(&edit.value);
          if (!value) return failure("visibility requires a tri-state value");
          blend.visibility = *value;
        } else {
          return failure("unknown Blend property identifier: " + edit.id);
        }
        if (!candidate.replace_blend(id, std::move(blend)))
          return failure("Blend edit failed atomically");
      } else if (const auto *boolean_source = candidate.find_boolean(id)) {
        auto boolean = *boolean_source;
        if (transform_property(edit.id)) {
          const auto *value = std::get_if<double>(&edit.value);
          if (!value || !is_finite(*value))
            return failure(edit.id + " requires a finite numeric value");
          double *target =
              edit.id == kTransformPositionX   ? &boolean.transform.position.x
              : edit.id == kTransformPositionY ? &boolean.transform.position.y
              : edit.id == kTransformRotation  ? &boolean.transform.rotation
              : edit.id == kTransformScaleX    ? &boolean.transform.scale.x
              : edit.id == kTransformScaleY    ? &boolean.transform.scale.y
              : edit.id == kTransformOriginX   ? &boolean.transform.origin.x
                                               : &boolean.transform.origin.y;
          *target = edited_number(*target, *value, edit.mode);
          boolean.transform.affine.reset();
        } else if (edit.id == kBooleanMode) {
          const auto *value = std::get_if<std::string>(&edit.value);
          const auto mode = value ? parse_boolean_mode(*value) : std::nullopt;
          if (!mode)
            return failure(
                "Boolean mode must be union, difference, intersection, exclude, or compound");
          const auto* track = candidate.find_container_animation_track(id, edit.id);
          if (track ? track->enabled : timeline_.auto_key) {
            if (!animation_component_editable(candidate, {id, edit.id}))
              return failure("Boolean mode animation is locked");
            blend_keys.push_back({{}, id, edit.id, std::string(boolean_mode_name(*mode))});
          } else boolean.mode = *mode;
        } else if (edit.id == kBooleanCompoundWindingRule) {
          const auto *value = std::get_if<std::string>(&edit.value);
          const auto rule = value ? parse_compound_winding_rule(*value)
                                  : std::nullopt;
          if (!rule)
            return failure(
                "Compound winding rule must be non-zero or even-odd");
          if (session.evaluated_document().find_boolean(id)->mode != BooleanMode::compound)
            return failure(
                "Compound winding rule applies only to Compound mode");
          const auto* track = candidate.find_container_animation_track(id, edit.id);
          if (track ? track->enabled : timeline_.auto_key) {
            if (!animation_component_editable(candidate, {id, edit.id}))
              return failure("Boolean winding animation is locked");
            blend_keys.push_back({{}, id, edit.id, std::string(compound_winding_rule_name(*rule))});
          } else boolean.compound_winding_rule = *rule;
        } else if (edit.id == kBooleanPunchDirection) {
          const auto *value = std::get_if<double>(&edit.value);
          if (!value || !is_finite(*value))
            return failure("Punch direction requires a finite number");
          const auto* track = candidate.find_container_animation_track(id, edit.id);
          const bool keyed = track ? track->enabled : timeline_.auto_key;
          // A relative edit offsets the displayed, sampled direction.
          const double shown = keyed && edit.mode != PropertyEditMode::absolute
              ? session.evaluated_document().find_boolean(id)->punch_direction
              : boolean.punch_direction;
          const double next = edited_number(shown, *value, edit.mode);
          if (!is_finite(next) || std::abs(next) > 3600.0)
            return failure("Punch direction must be within ±3600 degrees");
          if (keyed) {
            if (!animation_component_editable(candidate, {id, edit.id}))
              return failure("Punch direction animation is locked");
            blend_keys.push_back({{}, id, edit.id, next});
          } else boolean.punch_direction = next;
        } else if (edit.id == kBooleanPunchUseMotion) {
          const auto *value = std::get_if<bool>(&edit.value);
          if (!value) return failure("Punch Use Motion requires a Boolean value");
          const auto* track = candidate.find_container_animation_track(id, edit.id);
          if (track ? track->enabled : timeline_.auto_key) {
            if (!animation_component_editable(candidate, {id, edit.id}))
              return failure("Punch Use Motion animation is locked");
            blend_keys.push_back({{}, id, edit.id, *value});
          } else boolean.punch_use_motion = *value;
        } else if (edit.id == kBooleanPunchExit || edit.id == kBooleanPunchOutput) {
          const auto *value = std::get_if<std::string>(&edit.value);
          const bool exit = edit.id == kBooleanPunchExit;
          const auto exit_value = value && exit ? parse_punch_exit(*value) : std::nullopt;
          const auto output_value = value && !exit ? parse_punch_output(*value) : std::nullopt;
          if (exit ? !exit_value : !output_value)
            return failure(exit ? "Punch exit must be first or through"
                                : "Punch output must be bulge or slug");
          const auto* track = candidate.find_container_animation_track(id, edit.id);
          if (track ? track->enabled : timeline_.auto_key) {
            if (!animation_component_editable(candidate, {id, edit.id}))
              return failure("Punch animation is locked");
            blend_keys.push_back({{}, id, edit.id, *value});
          } else if (exit) boolean.punch_exit = *exit_value;
          else boolean.punch_output = *output_value;
        } else if (edit.id == kNodeEnabled) {
          const auto *value = std::get_if<bool>(&edit.value);
          if (!value)
            return failure("Boolean enabled state requires a Boolean value");
          boolean.enabled = *value;
        } else if (edit.id == kBooleanBaseFillEnabled) {
          const auto *value = std::get_if<bool>(&edit.value);
          if (!value)
            return failure(
                "Boolean top fill enabled state requires a Boolean value");
          const auto* track = candidate.find_container_animation_track(id, edit.id);
          if (track ? track->enabled : timeline_.auto_key) {
            if (!animation_component_editable(candidate, {id, edit.id}))
              return failure("Boolean top fill animation is locked");
            blend_keys.push_back({{}, id, edit.id, *value});
          } else {
            auto* fill = mutable_base_fill_entry(candidate, id);
            if (!fill) return failure("Boolean has no top fill");
            fill->enabled = *value;
          }
        } else if (edit.id == kNodeVisibility) {
          const auto *value = std::get_if<Visibility>(&edit.value);
          if (!value)
            return failure("visibility requires a tri-state value");
          boolean.visibility = *value;
        } else
          return failure("unknown Boolean property identifier: " + edit.id);
        if (!candidate.replace_boolean(id, std::move(boolean))) {
          return failure("Boolean edit failed atomically");
        }
      } else if (const auto *generate_source =
                     candidate.find_generate_modifier(id)) {
#include "growth_keyed_edit.inc"
        if (edit.id.starts_with("trail.") || edit.id.starts_with("highlight.") || edit.id.starts_with("extend.") || edit.id.starts_with("resampler.") ||
            edit.id.starts_with("trim.") || edit.id.starts_with("cross_cut.") || edit.id == kMorphProgress ||
            ((edit.id.starts_with("flow.") || edit.id == kGenerateLineJoin) &&
                generate_source->kind == GenerateModifierKind::flow_trails) ||
            ((edit.id.starts_with("image_trace.") || edit.id.starts_with("halftone.") || edit.id.starts_with("circle_packing.")) && animatable_property_type(candidate, id, edit.id))) {
          const auto* track = candidate.find_container_animation_track(id, edit.id);
          if (track ? track->enabled : timeline_.auto_key) {
            if (!animation_component_editable(candidate, {id, edit.id}))
              return failure("Generate animation is locked");
            auto generate = *generate_source;
            // Relative edits start at the displayed value and key only the
            // requested channel. Sampled companions never become authored base.
            double* numeric = edit.id == kExtendDistance ? &generate.extend_distance :
                edit.id == kCrossCutGapSize ? &generate.cross_cut.gap_size :
                edit.id == kMorphProgress ? &generate.morph_progress :
                edit.id == kTrimStart ? &generate.start : edit.id == kTrimEnd ? &generate.end :
                edit.id == kTrimOffset ? &generate.range_offset :
                edit.id == kResampleSpacing ? &generate.spacing :
                edit.id == kResampleTolerance ? &generate.tolerance :
                edit.id == kFlowStrength ? &generate.trail_strength :
                edit.id == kFlowNormalOffset ? &generate.trail_normal_offset :
                edit.id == kFlowProfileStart ? &generate.trail_profile[0] :
                edit.id == kFlowProfileMiddle ? &generate.trail_profile[1] :
                edit.id == kFlowProfileEnd ? &generate.trail_profile[2] : nullptr;
            std::uint32_t* frames = edit.id == kExtendFramesBack ? &generate.extend_frames_back :
                edit.id == kExtendFramesForward ? &generate.extend_frames_forward :
                edit.id == kFlowCopies ? &generate.trail_copies : edit.id == kFlowSeed ? &generate.trail_seed :
                edit.id == kFlowWarpDetail ? &generate.trail_warp_detail : nullptr;
            visit_highlight_number(generate.highlight, edit.id, [&](double& number, double, double) { numeric = &number; });
#define VECTO_TRAIL_NUMBER(M, L, LOW, HIGH, D) if (edit.id == "trail." #M) numeric = &generate.trail.M;
#include "vecto/core/trail_numbers.inc"
#undef VECTO_TRAIL_NUMBER
            visit_image_trace_number(generate.image_trace, edit.id, [&](auto& number, double, double) {
              if constexpr (std::is_integral_v<std::remove_cvref_t<decltype(number)>>) frames = &number;
              else numeric = &number;
            });
            visit_trim_number(generate.trim, edit.id, [&](auto& number, double, double) {
              if constexpr (std::is_integral_v<std::remove_cvref_t<decltype(number)>>) frames = &number;
              else numeric = &number;
            });
            visit_halftone_number(generate.halftone, edit.id, [&](auto& number, double, double) {
              if constexpr (std::is_integral_v<std::remove_cvref_t<decltype(number)>>) frames = &number;
              else numeric = &number;
            });
            visit_circle_packing_number(generate.circle_packing, edit.id, [&](auto& number, double, double) {
              if constexpr (std::is_integral_v<std::remove_cvref_t<decltype(number)>>) frames = &number;
              else numeric = &number;
            });
            if (track && numeric)
              if (const auto value = sample_track(*track, timeline_.current_frame))
                *numeric = std::get<double>(*value);
            if (track && frames)
              if (const auto value = sample_track(*track, timeline_.current_frame))
                *frames = static_cast<std::uint32_t>(std::get<std::int64_t>(*value));
            const auto applied = apply_generate_property_edit(generate, edit);
            if (!applied.ok) return applied;
            AnimationValue value;
            if (numeric) value = *numeric;
            else if (frames) value = static_cast<std::int64_t>(*frames);
            else if (edit.id == "trail.trace") value = std::string(trail_trace_name(generate.trail.trace));
            else if (edit.id == "trail.length_mode") value = std::string(trail_length_mode_name(generate.trail.length_mode));
            else if (edit.id == "trail.remap_by") value = std::string(trail_remap_by_name(generate.trail.remap_by));
            else if (edit.id == "trail.retract_at_rest") value = generate.trail.retract_at_rest;
            else if (edit.id == "trail.limit_speed_distance") value = generate.trail.limit_speed_distance;
            else if (edit.id == "image_trace.mode") value = std::string(image_trace_mode_name(generate.image_trace.mode));
            else if (edit.id == "image_trace.ignore_white") value = generate.image_trace.ignore_white;
            else if (edit.id.starts_with("circle_packing."))
              visit_circle_packing_choice(generate.circle_packing, edit.id, [&](const auto& choice, const auto& names) {
                value = std::string(names[static_cast<unsigned>(choice)]);
              });
            else if (edit.id == kFlowNoiseEnabled) value = generate.trail_noise_enabled;
            else if (edit.id == kFlowAlignment) value = std::string(outline_alignment_name(generate.trail_alignment));
            else if (edit.id == kGenerateLineJoin) value = std::string(generate_line_join_name(generate.line_join));
            else if (edit.id == "halftone.invert") value = generate.halftone.invert;
            else if (edit.id == "halftone.preserve_colors") value = generate.halftone.preserve_colors;
            else if (edit.id == "halftone.shape") value = std::string(kHalftoneShapes[static_cast<unsigned>(generate.halftone.shape)]);
            else if (edit.id == "halftone.channel") value = std::string(kHalftoneChannels[static_cast<unsigned>(generate.halftone.channel)]);
            else if (edit.id == "halftone.order") value = std::string(halftone_mark_name(generate.halftone.order));
            else if (edit.id == "halftone.fit") value = std::string(halftone_mark_name(generate.halftone.fit));
            else if (edit.id == "halftone.characters") value = generate.halftone.characters;
            else if (edit.id == "halftone.font_family") value = generate.halftone.font_family;
            else if (edit.id == "halftone.font_style") value = generate.halftone.font_style;
            else if (edit.id == kExtendStabilize) value = generate.extend_stabilize;
            else if (edit.id == kExtendStart) value = generate.extend_start;
            else if (edit.id == kExtendEnd) value = generate.extend_end;
            else if (edit.id == kCrossCutReverseObjects) value = generate.cross_cut.reverse_objects;
            else if (edit.id == kCrossCutReversePath) value = generate.cross_cut.reverse_path;
            else if (edit.id == kCrossCutTrimByGap) value = generate.cross_cut.trim_by_gap;
            else if (edit.id == "trim.reverse") value = generate.trim.reverse;
            else if (edit.id == kTrimConnectedNetwork) value = generate.trim.connected_network;
            else if (edit.id == "trim.units") value = std::string(trim_units_name(generate.trim.units));
            else if (edit.id == kTrimDistribution) value = std::string(range_distribution_name(generate.distribution));
            else if (edit.id == kResampleMode)
              value = std::string(resample_mode_name(generate.resample_mode));
            else value = std::string(extend_curve_mode_name(generate.extend_mode));
            primitive_keys.push_back({{}, id, edit.id, std::move(value)});
            continue;
          }
        }
        if (edit.id == kLoomSpline || edit.id == kLoomClosed || edit.id == kLoomConnection ||
            edit.id == kKnifeOutlineCutEdges) {
          auto edited = *generate_source;
          const auto applied = apply_generate_property_edit(edited, edit);
          if (!applied.ok) return applied;
          const auto* track = candidate.find_container_animation_track(id, edit.id);
          if (track ? track->enabled : timeline_.auto_key) {
            if (!animation_component_editable(candidate, {id, edit.id}))
              return failure("Generate animation is locked");
            const AnimationValue value = edit.id == kKnifeOutlineCutEdges ? AnimationValue{edited.knife_outline_cut_edges}
                : edit.id == kLoomClosed ? AnimationValue{edited.loom_closed}
                : edit.id == kLoomSpline ? AnimationValue{std::string(blend_spline_name(edited.loom_spline))}
                : AnimationValue{std::string(loom_connection_name(edited.loom_connection))};
            blend_keys.push_back({{}, id, edit.id, value});
            continue;
          }
        }
        auto generate = *generate_source;
        const auto applied = apply_generate_property_edit(generate, edit);
        if (!applied.ok)
          return applied;
        if (!candidate.replace_generate_modifier(id, std::move(generate)))
          return failure("Generate edit failed atomically");
      } else if (const auto *instance_source = candidate.find_instance(id)) {
        auto instance = *instance_source;
        if (transform_property(edit.id)) {
          const auto *value = std::get_if<double>(&edit.value);
          if (!value || !is_finite(*value))
            return failure(edit.id + " requires a finite numeric value");
          double *target =
              edit.id == kTransformPositionX   ? &instance.transform.position.x
              : edit.id == kTransformPositionY ? &instance.transform.position.y
              : edit.id == kTransformRotation  ? &instance.transform.rotation
              : edit.id == kTransformScaleX    ? &instance.transform.scale.x
              : edit.id == kTransformScaleY    ? &instance.transform.scale.y
              : edit.id == kTransformOriginX   ? &instance.transform.origin.x
                                               : &instance.transform.origin.y;
          *target = edited_number(*target, *value, edit.mode);
          instance.transform.affine.reset();
        } else if (edit.id == kNodeEnabled) {
          const auto *value = std::get_if<bool>(&edit.value);
          if (!value)
            return failure("instance enabled state requires a boolean value");
          instance.enabled = *value;
        } else {
          const auto *value = std::get_if<Visibility>(&edit.value);
          if (!value)
            return failure("visibility requires a tri-state value");
          instance.visibility = *value;
        }
        if (!candidate.replace_instance(id, std::move(instance)))
          return failure("instance edit failed atomically");
      } else if (const auto *path_source = candidate.find_path(id)) {
        auto path = *path_source;
        if (transform_property(edit.id)) {
          const auto *value = std::get_if<double>(&edit.value);
          if (!value || !is_finite(*value))
            return failure(edit.id + " requires a finite numeric value");
          double *target =
              edit.id == kTransformPositionX   ? &path.transform.position.x
              : edit.id == kTransformPositionY ? &path.transform.position.y
              : edit.id == kTransformRotation  ? &path.transform.rotation
              : edit.id == kTransformScaleX    ? &path.transform.scale.x
              : edit.id == kTransformScaleY    ? &path.transform.scale.y
              : edit.id == kTransformOriginX   ? &path.transform.origin.x
                                               : &path.transform.origin.y;
          *target = edited_number(*target, *value, edit.mode);
          path.transform.affine.reset();
        } else if (edit.id == kNodeEnabled) {
          const auto *value = std::get_if<bool>(&edit.value);
          if (!value)
            return failure("path enabled state requires a boolean value");
          path.enabled = *value;
        } else if (edit.id == kNodeVisibility) {
          const auto *value = std::get_if<Visibility>(&edit.value);
          if (!value)
            return failure("visibility requires a tri-state value");
          path.visibility = *value;
        } else
          return failure("unknown path property identifier: " + edit.id);
        if (!candidate.replace_path(id, std::move(path)))
          return failure("path edit failed atomically");
      } else if (const auto *primitive_source = candidate.find_primitive(id)) {
#include "property_editor_pattern_grid.inc"
        auto primitive = *primitive_source;
        const bool tetromino_parameter = primitive.kind == PrimitiveKind::tetromino &&
            (edit.id == kPrimitiveSize || edit.id == kPrimitiveTetrominoShape ||
             edit.id == kPrimitiveCornerRadius);
        const bool rose_parameter = primitive.kind == PrimitiveKind::rose &&
            (edit.id == kPrimitiveRadius || edit.id == kPrimitiveStartAngle ||
             edit.id == kPrimitiveRoseNumerator || edit.id == kPrimitiveRoseDenominator);
        const bool maurer_parameter = primitive.kind == PrimitiveKind::maurer_rose &&
            (edit.id == kPrimitiveRadius || edit.id == kPrimitiveStartAngle ||
             edit.id == kPrimitiveMaurerRoseN || edit.id == kPrimitiveMaurerRoseD);
        const auto* track = candidate.find_container_animation_track(id, edit.id);
        const bool lissajous_parameter = primitive.kind == PrimitiveKind::lissajous &&
            (edit.id == kPrimitiveWidth || edit.id == kPrimitiveHeight ||
             edit.id == kPrimitiveLissajousFrequencyX || edit.id == kPrimitiveLissajousFrequencyY ||
             edit.id == kPrimitiveLissajousPhase);
        const bool hypocycloid_parameter = primitive.kind == PrimitiveKind::hypocycloid &&
            (edit.id == kPrimitiveRadius || edit.id == kPrimitiveHypocycloidCusps ||
             edit.id == kPrimitiveHypocycloidLevels || edit.id == kPrimitiveHypocycloidPhase);
        const bool fractal_parameter = primitive.kind == PrimitiveKind::fractal_curve &&
            (edit.id == kPrimitiveWidth || edit.id == kPrimitiveHeight ||
             edit.id == kPrimitiveFractalAlgorithm || edit.id == kPrimitiveFractalOrder ||
             edit.id == kPrimitiveCornerRadius);
        const bool key_primitive = (tetromino_parameter || rose_parameter || maurer_parameter ||
            lissajous_parameter || hypocycloid_parameter || fractal_parameter) &&
            (track ? track->enabled : timeline_.auto_key);
        if (key_primitive) {
          if (const auto* shown = session.evaluated_document().find_primitive(id)) {
            if (edit.id == kPrimitiveSize) primitive.size = shown->size;
            else if (edit.id == kPrimitiveCornerRadius) primitive.corner_radius = shown->corner_radius;
            else if (edit.id == kPrimitiveRadius) primitive.radius = shown->radius;
            else if (edit.id == kPrimitiveStartAngle) primitive.start_angle = shown->start_angle;
            else if (edit.id == kPrimitiveRoseNumerator) primitive.rose_numerator = shown->rose_numerator;
            else if (edit.id == kPrimitiveRoseDenominator) primitive.rose_denominator = shown->rose_denominator;
            else if (edit.id == kPrimitiveMaurerRoseN) primitive.maurer_rose_n = shown->maurer_rose_n;
            else if (edit.id == kPrimitiveMaurerRoseD) primitive.maurer_rose_d = shown->maurer_rose_d;
            else if (edit.id == kPrimitiveWidth) primitive.width = shown->width;
            else if (edit.id == kPrimitiveHeight) primitive.height = shown->height;
            else if (edit.id == kPrimitiveLissajousFrequencyX)
              primitive.lissajous_frequency_x = shown->lissajous_frequency_x;
            else if (edit.id == kPrimitiveLissajousFrequencyY)
              primitive.lissajous_frequency_y = shown->lissajous_frequency_y;
            else if (edit.id == kPrimitiveLissajousPhase) primitive.lissajous_phase = shown->lissajous_phase;
            else if (edit.id == kPrimitiveHypocycloidCusps) primitive.hypocycloid_cusps = shown->hypocycloid_cusps;
            else if (edit.id == kPrimitiveHypocycloidLevels) primitive.hypocycloid_levels = shown->hypocycloid_levels;
            else if (edit.id == kPrimitiveHypocycloidPhase) primitive.hypocycloid_phase = shown->hypocycloid_phase;
            else if (edit.id == kPrimitiveFractalAlgorithm) primitive.fractal_algorithm = shown->fractal_algorithm;
            else if (edit.id == kPrimitiveFractalOrder) primitive.fractal_order = shown->fractal_order;
          }
        }
        if (const auto* spec = barcode_property(edit.id)) {
          auto intent = primitive.barcode.read();
          auto value = spec->read(intent);
          if (auto* number = std::get_if<double>(&value)) {
            const auto* input = std::get_if<double>(&edit.value);
            // Python and MCP may name a listed choice by its token (e.g. "CODE128").
            std::optional<double> named;
            if (const auto* token = std::get_if<std::string>(&edit.value)) {
              if (const auto* definition = find_property_definition(edit.id)) {
                const auto choice = std::ranges::find(definition->options, *token, &PropertyChoice::value);
                if (choice != definition->options.end()) {
                  named = static_cast<double>(choice->index);
                  input = &*named;
                }
              }
            }
            if (!input) {
              return failure("Barcode property requires a number or one of its listed choices");
            }
            *number = edited_number(*number, *input, edit.mode);
            if (edit.id == "primitive.barcode.height") {
              // Zero keeps the standard's automatic height.
              if (std::isfinite(*number) && *number != 0) {
                const auto range = barcode_height_range(intent);
                *number = std::clamp(*number, range.minimum, range.maximum);
              }
            }
            if (const auto options = barcode_option_values(edit.id, intent); options && std::isfinite(*number)) {
              auto chosen = std::round(*number);
              // Scrubbing below a range's minimum returns to the automatic value.
              if (options->choices.empty() && chosen != options->automatic) {
                chosen = chosen < options->minimum ? options->automatic : std::min(chosen, options->maximum);
              }
              if (!barcode_option_accepts(*options, static_cast<int>(chosen))) {
                // Name the accepted values so scripts can correct the request.
                std::string accepted;
                for (std::size_t index = 0; index < options->choices.size() && index < 12; ++index) {
                  accepted += (index ? ", " : "") + std::to_string(options->choices[index].value) +
                      " (" + options->choices[index].label + ")";
                }
                if (options->choices.size() > 12) {
                  accepted += ", …";
                }
                return failure(std::string(barcode_property_label(edit.id, intent)) +
                    " does not accept this value for the selected symbology; accepted: " + accepted);
              }
              *number = chosen;
            }
            if (edit.id == "primitive.barcode.input_mode" && *number == 2) {
              if (!barcode_supports_gs1(intent.symbology)) {
                return failure("The selected symbology does not accept GS1 data");
              }
            }
          } else if (auto* text_value = std::get_if<std::string>(&value)) {
            const auto* input = std::get_if<std::string>(&edit.value);
            if (!input) {
              return failure("Barcode property requires text");
            }
            *text_value = *input;
          } else if (auto* color = std::get_if<Color>(&value)) {
            const auto* input = std::get_if<Color>(&edit.value);
            if (!input) {
              return failure("Barcode property requires a color");
            }
            *color = *input;
          } else {
            const auto* input = std::get_if<bool>(&edit.value);
            if (!input) {
              return failure("Barcode property requires a boolean");
            }
            value = *input;
          }
          if (!valid_barcode_value(*spec, value)) {
            return failure("Invalid Barcode property value");
          }
          if (edit.id == "primitive.barcode.symbology") {
            change_barcode_symbology(intent, static_cast<int>(std::get<double>(value)));
          } else {
            spec->write(intent, value);
          }
          // A new payload, type or option can move the standard's height limits.
          // Keeping the stored height inside them makes the inspector, keys and
          // the drawn symbol agree.
          if (edit.id != "primitive.barcode.height") {
            fit_barcode_height(intent);
          }
          primitive.barcode.assign(std::move(intent));
        } else if (const auto* qr_spec = qr_code_property(edit.id)) {
          auto value = qr_spec->read(primitive.qr_code);
          if (auto* number = std::get_if<double>(&value)) {
            const auto* input = std::get_if<double>(&edit.value);
            if (!input) return failure("QR property requires a number");
            *number = edited_number(*number, *input, edit.mode);
          } else if (auto* text_value = std::get_if<std::string>(&value)) {
            const auto* input = std::get_if<std::string>(&edit.value);
            if (!input) return failure("QR property requires text");
            *text_value = *input;
          } else {
            const auto* input = std::get_if<bool>(&edit.value);
            if (!input) return failure("QR property requires a boolean");
            value = *input;
          }
          if (!valid_qr_code_value(*qr_spec, value)) return failure("Invalid QR Code property value");
          qr_spec->write(primitive.qr_code, value);
        } else if (transform_property(edit.id)) {
          const auto *value = std::get_if<double>(&edit.value);
          if (!value || !is_finite(*value))
            return failure(edit.id + " requires a finite numeric value");
          double *target =
              edit.id == kTransformPositionX   ? &primitive.transform.position.x
              : edit.id == kTransformPositionY ? &primitive.transform.position.y
              : edit.id == kTransformRotation  ? &primitive.transform.rotation
              : edit.id == kTransformScaleX    ? &primitive.transform.scale.x
              : edit.id == kTransformScaleY    ? &primitive.transform.scale.y
              : edit.id == kTransformOriginX   ? &primitive.transform.origin.x
                                               : &primitive.transform.origin.y;
          *target = edited_number(*target, *value, edit.mode);
          primitive.transform.affine.reset();
        } else if (edit.id == kNodeEnabled) {
          const auto *value = std::get_if<bool>(&edit.value);
          if (!value)
            return failure("primitive enabled state requires a boolean value");
          primitive.enabled = *value;
        } else if (edit.id == kPrimitiveDoubleSided ||
                   edit.id == kPrimitiveGridSpacingLinked ||
                   edit.id == kPrimitiveGridVerticalLines ||
                   edit.id == kPrimitiveGridHorizontalLines) {
          const auto* value = std::get_if<bool>(&edit.value);
          if (!value)
            return failure("primitive option requires a boolean value");
          if (edit.id == kPrimitiveDoubleSided) {
            primitive.double_sided = *value;
          } else if (edit.id == kPrimitiveGridSpacingLinked) {
            primitive.grid_spacing_linked = *value;
            if (*value && primitive.grid_x_segments && primitive.grid_y_segments)
              primitive.height = primitive_grid_spacing(primitive).x * primitive.grid_y_segments;
          } else if (edit.id == kPrimitiveGridVerticalLines) {
            primitive.grid_vertical_lines = *value;
          } else {
            primitive.grid_horizontal_lines = *value;
          }
        } else if (edit.id == kPrimitiveRoseNumerator || edit.id == kPrimitiveRoseDenominator) {
          const auto* value = std::get_if<double>(&edit.value);
          if (!value || !is_finite(*value)) return failure("Rose ratio requires a finite integer");
          auto& target = edit.id == kPrimitiveRoseNumerator
              ? primitive.rose_numerator : primitive.rose_denominator;
          const double next = edited_number(target, *value, edit.mode);
          if (!is_finite(next) || next < 1.0 || next > 64.0 || std::floor(next) != next)
            return failure("Rose numerator and denominator must be integers from 1 to 64");
          target = static_cast<std::uint32_t>(next);
        } else if (edit.id == kPrimitiveMaurerRoseN || edit.id == kPrimitiveMaurerRoseD) {
          const auto* value = std::get_if<double>(&edit.value);
          if (!value || !is_finite(*value)) return failure("Maurer Rose requires a finite integer");
          auto& target = edit.id == kPrimitiveMaurerRoseN
              ? primitive.maurer_rose_n : primitive.maurer_rose_d;
          const double next = edited_number(target, *value, edit.mode);
          if (!is_finite(next) || next < 1.0 || next > 360.0 || std::floor(next) != next)
            return failure("Maurer Rose n and d must be integers from 1 to 360");
          target = static_cast<std::uint32_t>(next);
        } else if (edit.id == kPrimitiveLissajousFrequencyX || edit.id == kPrimitiveLissajousFrequencyY) {
          const auto* value = std::get_if<double>(&edit.value);
          if (!value || !is_finite(*value)) return failure("Lissajous frequency requires a finite integer");
          auto& target = edit.id == kPrimitiveLissajousFrequencyX
              ? primitive.lissajous_frequency_x : primitive.lissajous_frequency_y;
          const double next = edited_number(target, *value, edit.mode);
          if (!is_finite(next) || next < 1.0 || next > 64.0 || std::floor(next) != next)
            return failure("Lissajous frequencies must be integers from 1 to 64");
          target = static_cast<std::uint32_t>(next);
        } else if (edit.id == kPrimitiveFractalAlgorithm) {
          const auto* value = std::get_if<double>(&edit.value);
          if (!value || !is_finite(*value) || *value < 0 ||
              *value >= kFractalCurveDefinitions.size() || std::floor(*value) != *value)
            return failure("Fractal Curve algorithm is invalid");
          primitive.fractal_algorithm = static_cast<FractalCurveAlgorithm>(*value);
        } else if (edit.id == kPrimitiveFractalOrder) {
          const auto* value = std::get_if<double>(&edit.value);
          if (!value || !is_finite(*value)) return failure("Fractal order requires a finite integer");
          const double next = edited_number(primitive.fractal_order, *value, edit.mode);
          if (!is_finite(next) || next < 1 || next > kFractalCurveMaxOrder || std::floor(next) != next)
            return failure("Fractal order must be an integer from 1 to 16");
          primitive.fractal_order = static_cast<std::uint32_t>(next);
        } else if (edit.id == kPrimitiveTetrominoShape) {
          const auto* value = std::get_if<double>(&edit.value);
          if (!value || !is_finite(*value) || *value < 0.0 || *value > 6.0 ||
              std::floor(*value) != *value)
            return failure("Tetromino shape must be I, O, T, S, Z, J, or L");
          primitive.tetromino_shape = static_cast<TetrominoShape>(*value);
        } else if (edit.id == kPrimitiveGridSpacingMode) {
          const auto* value = std::get_if<std::string>(&edit.value);
          const auto mode = value ? parse_grid_spacing_mode(*value) : std::nullopt;
          if (!mode) return failure("Grid spacing mode must be per-step or end-point");
          primitive.grid_spacing_mode = *mode;
        } else if (edit.id == kPrimitivePointCount || edit.id == kPrimitiveSeed ||
                   edit.id == kPrimitiveGridXSegments ||
                   edit.id == kPrimitiveGridYSegments) {
          const auto *value = std::get_if<double>(&edit.value);
          if (!value || !is_finite(*value))
            return failure("primitive integer property requires a finite number");
          const double current = edit.id == kPrimitivePointCount
              ? static_cast<double>(primitive.point_count)
              : edit.id == kPrimitiveSeed ? static_cast<double>(primitive.seed)
              : edit.id == kPrimitiveGridXSegments
                  ? static_cast<double>(primitive.grid_x_segments)
                  : static_cast<double>(primitive.grid_y_segments);
          const double next = edited_number(current, *value, edit.mode);
          const double maximum = edit.id == kPrimitivePointCount ? 1024.0
              : edit.id == kPrimitiveSeed ? 4294967295.0 : 256.0;
          if (next < 0.0 || next > maximum || std::floor(next) != next)
            return failure("primitive integer property is outside its valid range");
          if (edit.id == kPrimitivePointCount) {
            primitive.point_count = static_cast<std::uint32_t>(next);
          } else if (edit.id == kPrimitiveSeed) {
            primitive.seed = static_cast<std::uint32_t>(next);
          } else {
            set_primitive_grid_segments(primitive, edit.id == kPrimitiveGridXSegments,
                                        static_cast<std::uint32_t>(next));
          }
        } else if (edit.id == kPrimitiveGridSpacingX ||
                   edit.id == kPrimitiveGridSpacingY) {
          const auto* value = std::get_if<double>(&edit.value);
          if (!value || !is_finite(*value))
            return failure("Grid spacing requires a finite number");
          const auto spacing = primitive_grid_spacing(primitive);
          const double current = edit.id == kPrimitiveGridSpacingX ? spacing.x : spacing.y;
          const double next = edited_number(current, *value, edit.mode);
          if (next < 0.01 || next > 1000000.0)
            return failure("Grid spacing must be between 0.01 and 1000000");
          set_primitive_grid_spacing(primitive, edit.id == kPrimitiveGridSpacingX, next);
        } else if (edit.id == kPrimitiveHypocycloidCusps || edit.id == kPrimitiveHypocycloidLevels) {
          const auto* value = std::get_if<double>(&edit.value);
          if (!value || !is_finite(*value)) return failure("Hypocycloid count requires a finite integer");
          const bool cusps = edit.id == kPrimitiveHypocycloidCusps;
          auto& target = cusps ? primitive.hypocycloid_cusps : primitive.hypocycloid_levels;
          const double next = edited_number(target, *value, edit.mode);
          if (!is_finite(next) || next < (cusps ? 3 : 1) || next > (cusps ? 64 : 62) || std::floor(next) != next)
            return failure("Hypocycloid count is outside its integer range");
          target = static_cast<std::uint32_t>(next);
        } else if (numeric_property(edit.id)) {
          const auto *value = std::get_if<double>(&edit.value);
          if (!value || !is_finite(*value))
            return failure(edit.id + " requires a finite numeric value");
          double *target =
              edit.id == kPrimitiveWidth         ? &primitive.width
              : edit.id == kPrimitiveSize        ? &primitive.size
              : edit.id == kPrimitiveHeight      ? &primitive.height
              : edit.id == kPrimitiveLissajousPhase ? &primitive.lissajous_phase
              : edit.id == kPrimitiveHypocycloidPhase ? &primitive.hypocycloid_phase
              : edit.id == kPrimitiveRadius      ? &primitive.radius
              : edit.id == kPrimitiveInnerRadius ? &primitive.inner_radius
              : edit.id == kPrimitiveStartAngle  ? &primitive.start_angle
              : edit.id == kPrimitiveSweepAngle  ? &primitive.sweep_angle
              : edit.id == kPrimitiveCornerRadius ? &primitive.corner_radius
              : edit.id == kPrimitiveInnerCornerRadius ? &primitive.inner_corner_radius
              : edit.id == kPrimitiveThickness ? &primitive.thickness
              : edit.id == kPrimitiveHeadLength ? &primitive.head_length
              : edit.id == kPrimitiveHoleRadius ? &primitive.hole_radius
              : edit.id == kPrimitiveTopWidth ? &primitive.top_width
              : edit.id == kPrimitiveSkew ? &primitive.skew
              : edit.id == kPrimitiveMaterialDisplacementScale ? &primitive.material_displacement_scale
              : edit.id == kPrimitiveMaterialDisplacementMidlevel ? &primitive.material_displacement_midlevel
              : edit.id == kPrimitiveGridRandomOffsetX ? &primitive.grid_random_offset.x
              : edit.id == kPrimitiveGridRandomOffsetY ? &primitive.grid_random_offset.y
              : edit.id == kPrimitiveGridRandomScale ? &primitive.grid_random_scale
              : edit.id == kPrimitiveGridRandomScaleBias ? &primitive.grid_random_scale_bias
              : edit.id == kPrimitiveGridRandomRotation ? &primitive.grid_random_rotation
              : nullptr;
          if (!target) return failure("unknown primitive numeric property");
          *target = edited_number(*target, *value, edit.mode);
          if (primitive.kind == PrimitiveKind::grid &&
              primitive.grid_spacing_linked &&
              primitive.grid_spacing_mode == GridSpacingMode::per_step &&
              (edit.id == kPrimitiveWidth || edit.id == kPrimitiveHeight)) {
            const auto spacing = primitive_grid_spacing(primitive);
            set_primitive_grid_spacing(primitive, edit.id == kPrimitiveWidth,
                edit.id == kPrimitiveWidth ? spacing.x : spacing.y);
          }
          if (!is_finite(*target) ||
              ((edit.id == kPrimitiveCornerRadius ||
                edit.id == kPrimitiveInnerCornerRadius ||
                edit.id == kPrimitiveThickness || edit.id == kPrimitiveHeadLength ||
                edit.id == kPrimitiveHoleRadius || edit.id == kPrimitiveTopWidth ||
                edit.id == kPrimitiveGridRandomOffsetX ||
                edit.id == kPrimitiveGridRandomOffsetY ||
                edit.id == kPrimitiveGridRandomScale ||
                edit.id == kPrimitiveGridRandomRotation) && *target < 0.0))
            return failure("primitive numeric edit is invalid");
          if ((edit.id == kPrimitiveMaterialDisplacementScale ||
               edit.id == kPrimitiveMaterialDisplacementMidlevel) &&
              !valid_material_displacement(primitive.material_displacement_scale,
                                           primitive.material_displacement_midlevel))
            return failure(edit.id == kPrimitiveMaterialDisplacementScale
                ? "Displacement Scale must be between 0 and 10000 document units"
                : "Midlevel must be between 0 and 1");
        } else if (edit.id == kNodeVisibility) {
          const auto *value = std::get_if<Visibility>(&edit.value);
          if (!value)
            return failure("visibility requires a tri-state value");
          primitive.visibility = *value;
        } else
          return failure("unknown primitive property identifier: " + edit.id);
        if (key_primitive) {
          if (!valid_primitive_intent(primitive)) return failure("Primitive edit is invalid");
          AnimationValue value = edit.id == kPrimitiveTetrominoShape
              ? AnimationValue{static_cast<std::int64_t>(primitive.tetromino_shape)}
              : edit.id == kPrimitiveRoseNumerator
                  ? AnimationValue{static_cast<std::int64_t>(primitive.rose_numerator)}
              : edit.id == kPrimitiveRoseDenominator
                  ? AnimationValue{static_cast<std::int64_t>(primitive.rose_denominator)}
              : edit.id == kPrimitiveMaurerRoseN
                  ? AnimationValue{static_cast<std::int64_t>(primitive.maurer_rose_n)}
              : edit.id == kPrimitiveMaurerRoseD
                  ? AnimationValue{static_cast<std::int64_t>(primitive.maurer_rose_d)}
              : edit.id == kPrimitiveRadius ? AnimationValue{primitive.radius}
              : edit.id == kPrimitiveStartAngle ? AnimationValue{primitive.start_angle}
              : edit.id == kPrimitiveWidth ? AnimationValue{primitive.width}
              : edit.id == kPrimitiveHeight ? AnimationValue{primitive.height}
              : edit.id == kPrimitiveLissajousFrequencyX
                  ? AnimationValue{static_cast<std::int64_t>(primitive.lissajous_frequency_x)}
              : edit.id == kPrimitiveLissajousFrequencyY
                  ? AnimationValue{static_cast<std::int64_t>(primitive.lissajous_frequency_y)}
              : edit.id == kPrimitiveLissajousPhase ? AnimationValue{primitive.lissajous_phase}
              : edit.id == kPrimitiveHypocycloidCusps
                  ? AnimationValue{static_cast<std::int64_t>(primitive.hypocycloid_cusps)}
              : edit.id == kPrimitiveHypocycloidLevels
                  ? AnimationValue{static_cast<std::int64_t>(primitive.hypocycloid_levels)}
              : edit.id == kPrimitiveHypocycloidPhase ? AnimationValue{primitive.hypocycloid_phase}
              : edit.id == kPrimitiveFractalAlgorithm
                  ? AnimationValue{static_cast<std::int64_t>(primitive.fractal_algorithm)}
              : edit.id == kPrimitiveFractalOrder
                  ? AnimationValue{static_cast<std::int64_t>(primitive.fractal_order)}
              : AnimationValue{edit.id == kPrimitiveSize ? primitive.size : primitive.corner_radius};
          primitive_keys.push_back({{}, id, edit.id, value});
        } else if (!candidate.replace_primitive(id, std::move(primitive)))
          return failure("primitive edit failed atomically");
      }
