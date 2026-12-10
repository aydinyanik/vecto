// Included by hierarchy_evaluator.cpp inside apply_bend after the shared point-map
// context is prepared. Opens the per-item loop closed by the including source.
      const bool geometry_target = deformer_targets_geometry(bend.targets);
      const bool requested_material_target =
          deformer_targets_material(bend.targets);
      const bool material_target = requested_material_target &&
          deformer_has_material_point_map(bend);
      if (requested_material_target && !material_target)
        set_nonfatal({bend.id,
                      std::string(deformer_material_mapping_reason(bend)),
                      false});
      const bool final_material_quality =
          quality_ == EvaluationQuality::final;
      const MaterialMeshOptions mesh_options{
          quality_, context.host_to_view,
          final_material_quality ? 1048576U : 65535U,
          final_material_quality ? 1048576U : 65535U,
          static_cast<std::uint8_t>(final_material_quality ? 16U : 12U)};
      bool eligible_material_found = false;
      bool material_failure = false;
      bool material_frame_failure = false;
      const Point whole_input = deformer_input_center(items, *bend_inverse);
      for (auto &item : items) {
        if (!slice_batch.plans.empty()) context.slice_plan=slice_batch.plans[&item-items.data()];
        if (bend.kind == DeformerKind::inflate)
          if (const auto clip_warning = prepare_deformer_text_clip(item,"Inflate / Deflate")) {
            set_nonfatal({bend.id,*clip_warning,false}); continue;
          }
        const auto field_member = field_sample_index(item, &item - items.data(), items.size());
        bind_deformer_fields(context, bend, field_sampler, field_member, item.instance_selections, whole_input);
        restrict_deformer_fields(context, bend.id, item);
        context.raster_frame = !item.image_key.empty() || item.paint_raster;
        if (context.puppet_plan) {
          context.puppet_part = context.puppet_plan->part_for(item.owner);
          reference_fingerprint = bend_reference_fingerprint(context);
        }
        if (context.rig_binding_plan && context.rig_binding_plan->method == RigBindingMethod::weighted) {
          context.rig_binding_part = context.rig_binding_plan->part(item.owner);
          reference_fingerprint = bend_reference_fingerprint(context);
          if (!context.rig_binding_part)
            set_nonfatal({bend.id, std::string(document.name_of(item.owner)) + " has no weights; Rebind to weight it", false});
        }
        const auto relative = compose(*bend_inverse, item.world_matrix);
        std::optional<DrawItem> fit_input;
        if (bend.kind == DeformerKind::fit_curve) {
          context.fit_curve_plan=prepare_fit_curve(bend,scope,context);
          if (context.fit_curve_plan->warning) {
            set_nonfatal({bend.id,*context.fit_curve_plan->warning,false}); continue;
          }
          if (item.path && !fit_curve_contains(scope,transformed_bounds(item.path->bounds,relative))) {
            set_nonfatal({bend.id,"Fit to Curve input lies outside its source cage",false}); continue;
          }
          if (geometry_target) fit_input=item;
        }
        const auto relative_inverse = inverse(relative);
        const auto transport_entry =
            [&](auto& entry, Rect domain, AffineTransform source_to_bend,
                std::optional<AffineTransform> bend_to_output) {
          if (entry.kind != AppearanceEntryKind::fill ||
              !material_transport_eligible(entry.material)) return;
          eligible_material_found = true;
          std::optional<BendIntent> sampled_bend;  // one Field sampling copy per entry
          const auto mapping = [&](Point point) -> DeformerPointMapResult {
            const Point bend_point_value = transform_point(source_to_bend, point);
            Point result = bend_point_value;
            if (material_target) {
              const auto mapped = map_deformer_point(
                  bend_point_value, bend, scope, context, sampled_bend);
              if (!mapped.point) return mapped;
              result = *mapped.point;
            }
            if (bend_to_output)
              result = transform_point(*bend_to_output, result);
            return {result, std::nullopt};
          };
          if (geometry_target && !material_target && !entry.material_mesh &&
              !rebase_untransported_material(
                  entry.material, entry.mapping_bounds, source_to_bend, &entry.material_mapping_rebase))
            material_frame_failure = true;
          std::shared_ptr<const MaterialParameterMesh> mapped_mesh;
          if (entry.material_mesh) {
            if (geometry_target || material_target)
              mapped_mesh = transport_material_parameter_mesh(
                  *entry.material_mesh, mapping, mesh_options);
            else
              mapped_mesh = entry.material_mesh;
          } else if (material_target) {
            mapped_mesh = make_material_parameter_mesh(
                domain, mapping, mesh_options);
          }
          if ((entry.material_mesh || material_target) && !mapped_mesh) {
            material_failure = true;
            return;
          }
          entry.material_mesh = std::move(mapped_mesh);
        };
        for (auto& entry : item.appearance_program)
          transport_entry(entry, item.path ? item.path->bounds : item.local_bounds,
                          relative, geometry_target ? std::nullopt
                                                   : relative_inverse);
        for (auto& style : item.style_program)
          for (auto& entry : style.entries)
            transport_entry(entry,
                            item.path ? item.path->bounds : item.local_bounds,
                            relative, geometry_target ? std::nullopt
                                                     : relative_inverse);
        if (!geometry_target) {
          for (auto& layer : item.appearance_layers) {
            const auto layer_relative =
                compose(relative, layer.replay_transform);
            transport_entry(layer,
                            layer.path ? layer.path->bounds : item.local_bounds,
                            layer_relative, inverse(layer_relative));
          }
          // Material-only evaluation is a strict geometry pass-through: the
          // canonical path pointer, bounds, text plan, and world frame survive.
          ++update.scene_items_rebuilt;
          continue;
        }
        const auto input_path = item.path;
        auto input_paint_plan = item.text_paint_plan;
        auto input_appearance_layers = item.appearance_layers;
        auto input_clip_path = item.local_clip_path;
        if (!input_clip_path && item.local_clip)
          input_clip_path = rectangle_path(*item.local_clip);
        // Copies of the geometry hold where a partly selected path holds (Input).
        mark_unaffected_copies(bend.id, input_path, input_paint_plan, input_appearance_layers, input_clip_path);
        // Field-driven bends never read or store the cache; skip the key.
        const bool bend_cacheable = bend.field_assignments.empty();
        const auto key = bend_cacheable
            ? bend_cache_key(bend, item.path, relative, scope, quality_,
                             context.projective ? 0 : reference_fingerprint, bend_matrix)
            : ContentFingerprint{};
        const std::string fallback_key =
            bend.id.text() + '|' + item.owner.text() + '|' + item.source.text();
