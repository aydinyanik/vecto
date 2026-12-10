      const auto reference_in_bend_space =
          [&](const std::optional<Uuid>& reference) -> std::shared_ptr<const CanonicalPath> {
        if (!reference) return {};
        return evaluated_curve_reference(eval_context(), document, *reference, *bend_inverse, quality_);
      };
      context.spline_path=reference_in_bend_space(bend.spline);
      context.rail_path=reference_in_bend_space(bend.rail);
      if (bend.kind == DeformerKind::rig_binding) {
        std::string problem;
        const bool mesh = bend.rig_binding.method == RigBindingMethod::mesh;
        context.rig_binding_plan = prepare_document_rig_binding(document, bend.rig_binding, bend.id, *bend_inverse, problem,
            mesh ? rig_mesh_stiffness_sampler(bend, field_sampler, deformer_input_center(items, *bend_inverse))
                 : std::function<double(Point)>{});
        if (!problem.empty()) { set_nonfatal({bend.id, problem, false}); return items; }
        // A Mesh binding maps its items through its mesh (parts, raster depth order,
        // off-mesh tolerance) and publishes it for the canvas; its vector items keep
        // their authored order.
        if (mesh && context.rig_binding_plan->mesh) {
          context.puppet_plan = context.rig_binding_plan->mesh;
          next.rig_mesh_plans[bend.id] = context.puppet_plan;
          if (!context.puppet_plan->problem.empty()) set_nonfatal({bend.id, context.puppet_plan->problem, false});
        }
      }
      if (bend.kind == DeformerKind::fit_curve) {
        const GeometryReferenceResolver canonical_reference = [&](const Uuid& source) {
          // Preview tessellation is a display approximation, not the envelope's
          // authored boundary. Resolve the existing dependency at canonical quality.
          struct RestoreQuality {
            EvaluationQuality& value;
            EvaluationQuality previous;
            ~RestoreQuality() { value = previous; }
          } restore{quality_, std::exchange(quality_, EvaluationQuality::final)};
          return resolve_deformed_geometry(source);
        };
        context.spline_path=bend.fit_curve.boundary
            ? resolve_fit_curve_boundary(document,*bend.fit_curve.boundary,*bend_inverse,canonical_reference) : nullptr;
      }
      if (bend.kind == DeformerKind::spline || (bend.kind == DeformerKind::fit_curve && bend.fit_curve.auto_cage)) {
        // All children/glyphs share one modifier-local source frame.
        scope = {};
        bool first_source = true;
        for (const auto& item : items) if (item.path && !item.path->elements.empty()) {
          const auto local = bend.kind == DeformerKind::fit_curve
              ? fit_curve_source_bounds(*item.path) : item.path->bounds;
          const auto relative = compose(*bend_inverse, item.world_matrix);
          for (const Point corner : {Point{local.x, local.y}, Point{local.x + local.width, local.y},
                                    Point{local.x, local.y + local.height}, Point{local.x + local.width, local.y + local.height}}) {
            const auto p = transform_point(relative, corner);
            if (first_source) { scope = {p.x, p.y, 0, 0}; first_source = false; }
            else {
              const double right = std::max(scope.x + scope.width, p.x), bottom = std::max(scope.y + scope.height, p.y);
              scope.x = std::min(scope.x, p.x); scope.y = std::min(scope.y, p.y);
              scope.width = right - scope.x; scope.height = bottom - scope.y;
            }
          }
        }
        if (bend.kind == DeformerKind::spline) context.spline_plan = prepare_spline_deformer(context);
      }
      SliceExtendBatch slice_batch;
      if (bend.kind==DeformerKind::slice_extend) {
        Rect input_bounds{};
        for (const auto& item:items) if (item.path)
          input_bounds=united(input_bounds,transformed_bounds(item.path->bounds,compose(*bend_inverse,item.world_matrix)));
        const auto sources=bend.slice_extend.cutters
            ? resolve_deformed_geometry(*bend.slice_extend.cutters) : std::vector<DrawItem>{};
        context.slice_cutters=prepare_slice_extend_cutters(bend,sources,*bend_inverse,input_bounds);
        context.spline_path=context.slice_cutters->fingerprint_path;
        next.slice_cutter_paths[bend.id]=context.spline_path;
        if (bend.field_assignments.empty() && deformer_is_identity(bend)) return items;
        slice_batch=prepare_slice_extend_batch(document,bend,items,*bend_inverse,context,field_sampler);
        context.slice_fraction=slice_batch.fraction;
        if (slice_batch.warning) set_nonfatal({bend.id,*slice_batch.warning,false});
      }
