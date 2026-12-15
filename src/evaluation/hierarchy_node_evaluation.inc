    const auto append_empty_parent_proxy = [&](
        std::vector<ManipulationProxy>& proxies, const Uuid& node,
        const Uuid& owner, AffineTransform world, bool paint_visible) {
      if (owner != node || !paint_visible || !(document.find_group(node) ||
          document.find_boolean(node) || document.find_bend(node) ||
          document.find_generate_modifier(node))) return;
      const auto* transform = document.transform_of(node);
      if (!transform || !std::isfinite(transform->origin.x) ||
          !std::isfinite(transform->origin.y)) return;
      proxies.push_back({owner,
          {transform->origin.x - 24.0, transform->origin.y - 24.0, 48.0, 48.0},
          world, {}, true});
    };
    const bool has_layouts = std::ranges::any_of(document.groups(),
        [](const GroupIntent& group) { return group.layout.has_value(); });
    std::function<EvaluatedBranch(WalkState&, const Uuid &, AffineTransform,
                                  std::optional<Uuid>, bool, bool, bool, bool,
                                  std::vector<DrawItem>*)> evaluate_node_impl;
    const Document& evaluated_document = document;
    const auto evaluate_node = [&](const Uuid& node, AffineTransform parent_matrix,
        std::optional<Uuid> owner_override, bool root_transform, bool allow_cache,
        bool include_hidden, bool parent_paint_visible,
        std::vector<DrawItem>* cached_items_target = nullptr) {
      return evaluate_node_impl(root_state, node, parent_matrix, std::move(owner_override), root_transform,
          allow_cache, include_hidden, parent_paint_visible, cached_items_target);
    };
    // Point and geometry references resolve against the walk that consumes them: an
    // Instance's override walk sets these, so its generators read the overlay's
    // sources and keep their point results apart from the scene's.
    WalkState* reference_state{};
    std::unordered_map<Uuid, std::shared_ptr<const EvaluatedPointSource>>* reference_point_sources{};
    const auto resolve_geometry_stage = [&](const Uuid& id, bool deformers) -> std::vector<DrawItem> {
      if(!resolving_geometry.insert(id).second)return {};
      const bool previous_deformers = std::exchange(reference_deformers, deformers);
      WalkState& reference_walk = reference_state ? *reference_state : root_state;
      const Document& reference_document = reference_walk.document ? *reference_walk.document : evaluated_document;
      const auto world=reference_document.world_matrix(id);
      auto result = world
          ? std::move(evaluate_node_impl(reference_walk, id, *world, {}, true, true, true, true, nullptr).items).take()
          : std::vector<DrawItem>{};
      expand_particle_batches(result); // References consume member geometry.
      reference_deformers = previous_deformers;
      resolving_geometry.erase(id);return result;
    };
    GeometryReferenceResolver resolve_geometry = [&](const Uuid& id) {
      return resolve_geometry_stage(id, false);
    };
    resolve_deformed_geometry = [&](const Uuid& id) {
      return resolve_geometry_stage(id, true);
    };
    PointSourceResolver resolve_points = [&](const Uuid& id) -> std::shared_ptr<const EvaluatedPointSource> {
      const Document& document = reference_state && reference_state->document ? *reference_state->document
                                                                                : evaluated_document;
      auto& published = reference_point_sources ? *reference_point_sources : next.point_sources;
      if(const auto* fluid=document.physics.fluid(id);fluid&&fluid->enabled) {
        const auto found=std::ranges::find(physics_fluids_,id,&PhysicsFluidFrame::owner);
        if(found!=physics_fluids_.end()) {
          auto output=fluid_points(document,*found);published[id]=output;return output;
        }
      }
      if (const auto cached = published.find(id); cached != published.end()) return cached->second;
      if (!reference_point_sources && !affected.contains(id) && !structural && !skipped_revisions) {
        if (const auto cached = scene_.point_sources.find(id); cached != scene_.point_sources.end()) {
          next.point_sources[id] = cached->second; return cached->second;
        }
      }
      if (const auto geometry = graph_evaluation_.geometry.find(id.text()); geometry != graph_evaluation_.geometry.end()) {
        auto output = std::make_shared<EvaluatedPointSource>();
        const auto* object = document.object_of(id);
        if (object && object->enabled) for (const auto& member : geometry->second->members) {
          for (const auto& anchor : output_points(*member.path).elements) {
            PointCloudPoint point;
            point.point_id = static_cast<std::uint32_t>(output->points.size() + 1);
            point.id = Uuid{id.text() + "/graph/" + std::to_string(*point.point_id)};
            point.position = transform_point(member.local_matrix, anchor.points[0]);
            const Rect bounds{point.position.x, point.position.y, 0, 0};
            output->bounds = output->bounds ? united(*output->bounds, bounds) : bounds;
            output->points.push_back(std::move(point));
          }
        }
        published[id] = output; return output;
      }
      if (!resolving_points.insert(id).second) {
        auto empty = std::make_shared<EvaluatedPointSource>();
        empty->warning = "Point Generator source contains a dependency cycle"; return empty;
      }
      std::vector<DrawItem> input;
      if(const auto* generator=document.find_point_generator(id)) {
        const auto reference=point_generation_reference(*generator);
        // Reference sampling ignores the reference's deformers (docs/features/generators.md).
        if(reference&&!document.point_source(*reference))input=resolve_geometry(*reference);
      }
      auto output=evaluate_point_source(eval_context(),document,id,input,*point_source_cache_,quality_,resolve_points,appearance_probe_resolver(document,id),trim_frame_/document.timeline(artboard.id).fps,sound_audio_resolver());
      resolving_points.erase(id);
      if (output->warning) set_nonfatal(EvaluationWarning{id, *output->warning, false});
      published[id] = output;
      return output;
    };
    // References share this walk's sampled geometry and published media.
    auto walk = eval.with_points([&](const Uuid& id, bool) -> std::shared_ptr<const PointFieldIndex> {
      if (physics_particles_)
        if (const auto frame=std::ranges::find(*physics_particles_,id,&ParticleFrame::owner);frame!=physics_particles_->end())
          return particle_field_points(frame->particles,frame->origin,frame->units_per_meter);
      const auto cloud=resolve_points(id);
      return cloud?point_field_cloud(document,id,*cloud):nullptr;
    });
    walk.images = image_resolver(); walk.curves = curve_reference_resolver(resolve_deformed_geometry); walk.curve_document = &document;
    walk.regions = region_reference_resolver(resolve_deformed_geometry); walk.quality = quality_;
    const EvalContextBinding walking(context_, walk);
    evaluate_node_impl = [&](WalkState& state, const Uuid &node, AffineTransform parent_matrix,
                        std::optional<Uuid> owner_override, bool root_transform,
                        bool allow_cache, bool include_hidden,
                         bool parent_paint_visible,
                         std::vector<DrawItem>* cached_items_target) -> EvaluatedBranch {
      // This strand's state shadows the walk's (the root state in the serial walk).
      auto& [update, warning, nonfatal_warning, resolving_points, resolving_geometry, reference_deformers,
             branch_warning_scope, writes, walk_document] = state;
      // An Instance's source walk reads its override overlay (INSTANCE-002).
      const Document& document = walk_document ? *walk_document : evaluated_document;
      const auto set_nonfatal = [&](EvaluationWarning value) { strand_nonfatal(nonfatal_warning, std::move(value)); };
      const auto evaluate_node = [&](const Uuid& child, AffineTransform matrix, std::optional<Uuid> child_owner,
          bool child_root, bool child_cache, bool child_hidden, bool child_visible, std::vector<DrawItem>* target = nullptr) {
        return evaluate_node_impl(state, child, matrix, std::move(child_owner), child_root, child_cache,
                                  child_hidden, child_visible, target);
      };
      if (excluded && node == *excluded) return {};
      if (selection_object(document, node)) return {};
      if (const auto* effector = document.find_effector(node);
          effector && effector->kind == EffectorKind::sampler) return {};
      // Point references read geometry before deformers; Maze cutters need the
      // evaluated contour. Neither private evaluation may use the rendered cache.
      const bool reference_sampling=!resolving_geometry.empty();
      const bool skip_reference_deformers = reference_sampling && !reference_deformers;
      allow_cache=allow_cache && !reference_sampling;
      if (resolving_points.contains(node)) return {};
      ++update.flattened_rows;
      if (capture_root && update.flattened_rows > 16384) {
        warning = EvaluationWarning{node, "Collapse evaluation exceeds its 16384-visit command budget", false};
        return {};
      }
      if (capture_root) {
        std::size_t depth{};
        for (auto cursor = std::optional{node}; cursor; cursor = document.parent_of(*cursor)) {
          if (++depth > 128) {
            warning = EvaluationWarning{node, "Collapse hierarchy exceeds its 128-level command budget", false};
            return {};
          }
          const auto* container = document.find_generate_modifier(*cursor);
          const bool particle_source_parent = *cursor != node && container && container->kind == GenerateModifierKind::particle_system;
          if ((document.physics.rigid_body(*cursor) && !particle_source_parent) || document.physics.rope(*cursor) ||
              document.physics.physics_bake(*cursor) || document.attachments.attachment_tag(*cursor)) {
            warning = EvaluationWarning{node, "Collapse cannot sample physics/attachment-driven dependencies", false};
            return {};
          }
        }
        if (const auto* group = document.find_group(node); !capture_scene && group && group->filter_layer) {
          warning = EvaluationWarning{node, "Collapse cannot capture a raster or temporal Filter Layer", false};
          return {};
        }
      }
      const auto* visibility_generate = document.find_generate_modifier(node);
      const bool independent_highlight = visibility_generate &&
          visibility_generate->kind == GenerateModifierKind::edge_highlight;
      const bool excluded_guide = exclude_guides_ && document.object_of(node) && document.object_of(node)->guide;
      const auto visibility = document.visibility_of(node).value_or(Visibility::off);
      const bool node_paint_visible = !excluded_guide && ((canvas_isolation_.active() && canvas_isolation_.contains(document, node)) ||
          (visibility == Visibility::inherit ? parent_paint_visible : visibility == Visibility::on));
      const bool child_paint_visible = independent_highlight ? parent_paint_visible : node_paint_visible;
      if (!child_paint_visible && !include_hidden && (excluded_guide || !document.children_of(node) || document.children_of(node)->empty())) return {{}, {}, true, kEmptyBranch};
      // A Material's children are its graph's sources (procedural-materials.md 6.5): drawn in its
      // place only while it is disabled, like a bypassed generator's.
      const bool material = document.node_kind(node) == NodeKind::material;
      const bool material_bypassed = material && document.enabled_of(node) == false;
      const bool disabled_source = !material_bypassed &&
          document.enabled_of(node) == false &&
          (document.raster.find_image(node) || document.find_text(node) ||
           (document.find_group(node) && !document.find_group(node)->filter_layer && !document.find_group(node)->layout &&
             !document.find_group(node)->dimension && !document.find_group(node)->perspective && !document.find_group(node)->pattern && !document.find_group(node)->live_paint) ||
           document.find_instance(node) ||
           document.find_primitive(node) || document.find_path(node));
      if (disabled_source)
        return {{}, {}, true, kEmptyBranch};
      const auto *local = document.transform_of(node);
      if (!local) {
        warning = EvaluationWarning{node, "local transform unavailable", true};
        return {};
      }
      auto node_matrix =
          root_transform ? parent_matrix
                         : compose(parent_matrix, attachment_local_matrix(document,node));
#include "recording_overlay_evaluation.inc"
      if (!root_transform && maze_solution_transform_source(document,node)) {
        const auto world=document.world_matrix(node);
        if (!world) {warning=EvaluationWarning{node,"Maze Solution transform unavailable",true};return {};}
        node_matrix=*world;
        if (owner_override) {
          const auto parent=document.parent_of(node);
          const auto ordinary=parent?document.world_matrix(*parent):
              std::optional{affine_from(document.owning_artboard(node)->transform)};
          const auto input=ordinary?inverse(compose(*ordinary,layout_input_matrix(document,node))):std::nullopt;
          if (input) node_matrix=compose(compose(parent_matrix,*input),node_matrix);
        }
      }
      // Layout is evaluated once per visit: the fingerprint and a rebuild share it.
      const auto layout = layout_of(document, node) ? std::optional{evaluate_layout(document, node)} : std::nullopt;
      const auto structure_fingerprint = subtree_structure_fingerprint(
          document, node, has_layouts, layout ? &*layout : nullptr);
      if (allow_cache && !affected.contains(node)) {
        const auto cached = subtree_cache_.find(node);
        if (cached != subtree_cache_.end() &&
            cached->second.structural_fingerprint == structure_fingerprint) {
          const auto& entry = cached->second;
          // An unchanged subtree under a translated parent is moved, not
          // re-evaluated. The entry keeps its own parent, so moves never accumulate.
          const auto offset = entry.parent_matrix == parent_matrix ? std::optional<Point>{Point{}}
              : entry.translatable ? translation_between(entry.parent_matrix, parent_matrix)
                                   : std::nullopt;
          // The flat move in artboard space, which the cached 3D placements follow.
          AffineTransform shift;
          if (offset && *offset != Point{}) {
            shift.tx = offset->x; shift.ty = offset->y;
            const auto board_inverse = inverse(affine_from(artboard.transform));
            if (board_inverse) shift = compose(*board_inverse, compose(shift, affine_from(artboard.transform)));
          }
          // A parent's depth or 3D rotation change is not a flat move: the cached 3D
          // placements (a Shadow Catcher under a dragged 3D Layer) are evaluated again.
          if (offset && cached_occurrence_world_follows(entry.occurrence_world, document, node, spatial_matrix(shift))) {
            const bool moved = *offset != Point{};
            // Root assembly copies straight into its publication buffer.
            EvaluatedBranch hit{cached_items_target ? DrawItemRuns{} : DrawItemRuns{entry.runs}.translated(*offset),
                                entry.manipulation_proxies, entry.translatable, moved ? 0 : entry.generation, entry.occurrences};
            if (cached_items_target) copy_draw_items(entry.runs, *offset, *cached_items_target);
            if (moved) {
              translate_evaluated_occurrences(hit.occurrences, spatial_matrix(shift));
              for (auto& proxy : hit.manipulation_proxies) translate_proxy(proxy, *offset);
            }
            if (entry.warning && !nonfatal_warning) nonfatal_warning = entry.warning;
            // A reused branch keeps what its deformers published (Mesh plans, Slice cutters),
            // also on a structural revision, where the scene-wide carry keeps none.
            if (structural)
              carry_deformer_publications(scene_, next, [&](const Uuid& id) {
                for (std::optional<Uuid> cursor{id}; cursor; cursor = document.parent_of(*cursor))
                  if (*cursor == node) return document.find_bend(id) != nullptr;
                return false;
              });
            return hit;
          }
        }
      }

      BranchWarningScope warning_scope(nonfatal_warning, branch_warning_scope);
      const Uuid owner = owner_override.value_or(node);
      if (layout && !layout->diagnostics.empty()) set_nonfatal({node, layout->diagnostics.front(), false});
      const auto apply_composite_scope = [&](EvaluatedBranch& branch) {
        apply_occurrence_composite_scope(document, node, branch.items, independent_highlight,
            layout && layout->settings.clip_content && document.enabled_of(node).value_or(false)
                ? std::optional{layout->frame} : std::nullopt, node_matrix);
      };
      std::vector<DrawItem> own_items;
      EvaluatedOccurrences own_occurrences, child_occurrences;
      std::vector<EvaluatedOccurrences> generated_sources;
      std::optional<SceneItemBufferPool::Items> root_graph_buffer;
      const auto geometry_at = graph_evaluation_.geometry.find(node.text());
      const auto* graph_geometry = geometry_at == graph_evaluation_.geometry.end() ? nullptr : geometry_at->second.get();
      std::vector<ManipulationProxy> manipulation_proxies;
      if (layout) manipulation_proxies.push_back({owner, layout->frame, node_matrix, {}});
      // A Pattern's frame is its tile cell, centered on its origin.
      if (const auto* group = document.find_group(node); group && group->pattern)
        manipulation_proxies.push_back({owner, {-group->pattern->width * .5, -group->pattern->height * .5,
                                                group->pattern->width, group->pattern->height}, node_matrix, {}});
      if (document.point_source(node)) {
        const auto output = resolve_points(node);
        if (output && output->bounds) manipulation_proxies.push_back({owner, *output->bounds, node_matrix, {}});
      }
      if (const auto* group = document.find_group(node); group && group->composition) {
#include "hierarchy_composition_evaluation.inc"
      } else if (graph_geometry) {
        if (cached_items_target) {
          if (!branch_item_buffers_) branch_item_buffers_ = std::make_shared<SceneItemBufferPool>();
          root_graph_buffer.emplace(branch_item_buffers_->acquire(graph_geometry->members.size()));
          own_items.swap(root_graph_buffer->edit());
        } else {
          own_items.reserve(graph_geometry->members.size());
        }
        // The last solid-only program resolved, and the looks (Set Appearance) it was resolved for.
        std::optional<EvaluatedAppearanceProgram> shared_solid_appearance;
        Uuid shared_fill_appearance, shared_stroke_appearance;
        for (const auto& member : graph_geometry->members) {
          DrawItem item;
          item.owner = owner; item.source = owner != node ? node : Uuid{};
          item.artboard_owner = artboard.id; item.path = member.path;
          item.canonical_filled_region = member.filled_region;
          item.world_matrix = compose(node_matrix, member.local_matrix);
          item.transform = decompose(item.world_matrix).value_or(TransformIntent{});
          item.local_bounds = member.path->bounds;
          item.transformed_bounds = transformed_bounds(item.local_bounds, item.world_matrix);
          item.visual_bounds = padded(item.transformed_bounds, 1.0);
          item.member_index = member.index; item.member_count = member.count;
          item.graph_fill_appearance = member.fill_appearance;
          item.graph_stroke_appearance = member.stroke_appearance;
          item.graph_appearance_values = member.appearance_values;
          // A shape with its own values resolves its own program.
          if (shared_solid_appearance && !member.appearance_values &&
              shared_fill_appearance == member.fill_appearance &&
              shared_stroke_appearance == member.stroke_appearance) {
            // Solid paint has no member-local mapping. Keep its immutable program shared
            // among the members of one look, just as native generator occurrences do.
            item.appearance_program = *shared_solid_appearance;
            item.appearance_resolved = true;
            update_appearance_visual_bounds(item);
          } else {
            std::optional<EvaluationWarning> local_warning;
            apply_appearance_program(document, node, item, &local_warning);
            if (local_warning) set_nonfatal(std::move(*local_warning));
            const bool solid = item.style_program.empty() &&
                std::ranges::all_of(item.appearance_program.view(), [](const auto& entry) {
                   return entry.kind == AppearanceEntryKind::fill && !entry.tag &&
                       entry.material.type == FillMaterialType::solid && !entry.blend_paint &&
                      !entry.path_length_material && entry.sdf_sources.empty();
                });
            shared_solid_appearance.reset();
            if (solid && !member.appearance_values) {
              shared_solid_appearance = item.appearance_program;
              shared_fill_appearance = member.fill_appearance;
              shared_stroke_appearance = member.stroke_appearance;
            }
            ++update.appearance_resolutions;
          }
          own_items.push_back(std::move(item));
          ++update.scene_items_rebuilt;
        }
      } else if (const auto *instance = document.find_instance(node)) {
        std::vector<Uuid> rejected; WalkState source_state = state;
        const auto override_document = instance_overlays_.get().walk_document(document, *instance, rejected);
        source_state.document = override_document ? &*override_document : &document;
        if (!rejected.empty()) set_nonfatal({node, "An Instance override no longer fits its source property", false});
        // The overlay's generators resolve their point and geometry references through it.
        std::unordered_map<Uuid, std::shared_ptr<const EvaluatedPointSource>> overlay_point_sources;
        WalkState* const enclosing_reference_state = reference_state;
        auto* const enclosing_point_sources = reference_point_sources;
        if (override_document) {
          reference_state = &source_state;
          reference_point_sources = &overlay_point_sources;
        }
        // The source is walked at the Instance's placement; Fields inside it move along
        // (instance_field_placement), for the walk's consumers and for its items' FX.
        auto placements = std::make_shared<InstancePlacements>();
        const auto source_world = source_state.document->world_matrix(instance->source);
        if (const auto source_inverse = source_world ? inverse(*source_world) : std::nullopt)
          placements->push_back({instance->source, compose(node_matrix, *source_inverse)});
        if (const auto& outer = eval_context().instance_placements)
          placements->insert(placements->end(), outer->begin(), outer->end());
        EvalContext placed_context = eval_context();
        placed_context.instance_placements = placements;
        const EvalContextBinding placed_binding(context_, placed_context);
        const auto evaluate_source = [&] {
          return evaluate_node_impl(source_state, instance->source, node_matrix, owner, true, false, include_hidden,
                                    node_paint_visible, nullptr);
        };
        // A replay's key omits an enclosing Instance's overrides, so a source walked
        // inside an override overlay is evaluated rather than replayed or recorded.
        auto source_branch = document.node_overlay()
            ? evaluate_source()
            : instance_overlays_.get().source_branch(source_state, *source_state.document, *instance, affected,
                                                     node_matrix, owner, include_hidden, node_paint_visible,
                                                     evaluate_source);
        reference_state = enclosing_reference_state;
        reference_point_sources = enclosing_point_sources;
        if (warning) return {};
        reference_evaluated_occurrences(source_branch.occurrences, document, node, instance->source, artboard.id);
        own_occurrences = std::move(source_branch.occurrences);
        auto source_items = std::move(source_branch.items).take();
        expand_particle_batches(source_items);
        for (auto& item : source_items) {
          prepend_occurrence_expansion(item, {OccurrenceExpansionKind::instance_reference, node, instance->source, 0});
          // A nested Instance already recorded the whole chain, this one included.
          if (!item.instance_placements) item.instance_placements = placements;
        }
        own_items = std::move(source_items);
        manipulation_proxies = std::move(source_branch.manipulation_proxies);
      } else if (const auto* image = document.raster.find_image(node)) {
        PrimitiveIntent proxy;
        proxy.kind = PrimitiveKind::rectangle;
        proxy.id = image->id;
        // A file named by a Data Source cell replaces the source in this pass (data-sources.md 6.4).
        const auto chosen_file = sample_image_source(eval_context(), document, *image);
        const auto chosen = chosen_file.empty() || !data_tables_ ? nullptr : data_tables_->image(chosen_file);
        ImagePlacement placement{image->width, image->height, {}};
        if (!chosen_file.empty()) placement = place_image(*image, chosen ? chosen->pixels.get() : nullptr);
        proxy.width = placement.width;
        proxy.height = placement.height;
        std::optional<EvaluationWarning> local_warning;
        // A Gaussian Splat draws as a 3D Layer paint command (below), never as a bitmap.
        auto item = is_editorial_audio(*image) || image->splat ? std::optional<DrawItem>{}
            : make_primitive_item(proxy, BasePaint{}, artboard, owner, node_matrix, update, local_warning, nullptr, writes);
        if (item) {
          item->image_key = image_content_key(*image);
          bool exact = true;
          if (!chosen_file.empty()) {
            // Pixels that are still loading, and files that cannot be shown, draw the placeholder.
            item->image_key = "data-file:" + chosen_file;
            if (chosen) item->image_pixels = chosen->pixels;
            if (chosen && chosen->status != DataImageStatus::ready)
              local_warning = EvaluationWarning{image->id, chosen->message, false};
            if (placement.drawn) {
              item->local_clip = item->local_bounds;
              item->local_bounds = *placement.drawn;
            }
          } else if (image->gltf) { item->image_pixels = gltf_frame_sample(document, *image, trim_frame_ / document.timeline(artboard.id).fps, &eval_context(), &material_field_cache_); if(const auto* frame=dynamic_cast<const GltfFrame*>(item->image_pixels->external.get());frame && !frame->texture_warning.empty())local_warning=EvaluationWarning{image->id,frame->texture_warning,false}; exact = enclosing_layer_3d(document,image->id).has_value() || quality_ == EvaluationQuality::final || gltf_frame_ready(*item->image_pixels); }
          else if (image->video && image->video_source) {
            const auto fps = document.timeline(artboard.id).fps;
            const auto reader = playback_video_readers_.find(image->video_source);
            const bool wait = quality_ == EvaluationQuality::final || PlaybackCache::on_worker();
            const auto cadence = image->video->retime.remove_duplicates ? image->video_source->cadence(wait, video_analysis_stop_) : nullptr;
            const auto frame = retimed_video_frame(document, *image, trim_frame_ / fps, fps,
                quality_ == EvaluationQuality::final, [&](double seconds, bool& sample_exact) {
                  if (reader != playback_video_readers_.end()) return reader->second->frame(seconds);
                  auto pixels = image->video_source->render_frame(seconds, wait, &sample_exact, video_analysis_stop_);
                  // A paused temporal capture shows the exact frame once it is decoded.
                  if (!sample_exact && exact_video_requests_) image->video_source->request_exact(seconds);
                  return pixels;
                }, cadence.get());
            item->image_pixels = frame.pixels;
            item->video_retime = frame.retime; item->video_provenance = video_provenance(frame, item->image_key, cadence.get());
            // Live playback cannot wait: request the next sample now, decoded in the background.
            if (!wait && reader == playback_video_readers_.end() && frame.exact && frame.prefetch >= 0)
              (void)image->video_source->render_frame(frame.prefetch, false);
            // Outside its active range a clip draws nothing and has no frame to wait for.
            exact = !frame.active || (frame.exact && bool(item->image_pixels));
          } else if (image->streamed && image->video_source) sample_scan_image(document, *image, trim_frame_,
                quality_ == EvaluationQuality::final || PlaybackCache::on_worker(), *item, exact);
          else item->image_pixels = image_pixels(*image);
          item->image_pending = !exact;
          if (image->video && quality_ == EvaluationQuality::final && !item->image_pixels)
            local_warning = EvaluationWarning{image->id, "Video frame unavailable: " + image->name, false};
          apply_appearance_program(document, node, *item, &local_warning);
          own_items.push_back(std::move(*item));
          ++update.scene_items_rebuilt;
        }
        if (local_warning) set_nonfatal(std::move(*local_warning));
      } else if (const auto* layer = document.raster.find_paint_layer(node)) {
        std::optional<EvaluationWarning> local_warning;
        ++update.intent_items_examined;
        if (auto item = make_paint_layer_item(*layer, artboard, owner, node_matrix)) {
          // Inside a Pattern each lattice copy shows only its own cell; the apron feeds filtering.
          if (const auto wrap = paint_layer_pattern_wrap(document, node))
            item->local_clip = Rect{double(wrap->x0) / layer->density, double(wrap->y0) / layer->density,
                                    double(wrap->width) / layer->density, double(wrap->height) / layer->density};
          apply_appearance_program(document, node, *item, &local_warning);
          own_items.push_back(std::move(*item));
          ++update.scene_items_rebuilt;
        }
        if (local_warning) set_nonfatal(std::move(*local_warning));
      } else if (const auto *text = document.find_text(node)) {
        auto sized = *text;
        if (const auto assigned = layout_assigned_frame(document, node)) {
          sized.layout_mode = TextLayoutMode::area; sized.frame_width = assigned->width; sized.frame_height = assigned->height;
        }
        // Text Fields (data-sources.md 9.6) vary this copy only, per Clone-space copy.
        const auto text_fields = sample_text_fields(eval_context(), document, sized, node_matrix);
        if (text_fields.warning) set_nonfatal(*text_fields.warning);
        std::optional<EvaluationWarning> local_warning;
        auto item = make_text_item(document, sized, artboard, owner, node_matrix, update,
                                   local_warning);
        if (item && local_warning)
          set_nonfatal(std::move(*local_warning));
        else if (local_warning)
          warning = std::move(local_warning);
        if (item) {
          apply_appearance_program(document, node, *item, &local_warning);
          apply_text_field_colors(text_fields, *item);
          ++update.appearance_resolutions;
          if (local_warning)
            set_nonfatal(std::move(*local_warning));
          own_items.push_back(std::move(*item));
          ++update.scene_items_rebuilt;
        }
      } else if (const auto *authored_primitive = document.find_primitive(node)) {
        auto fielded = *authored_primitive; const auto *primitive = &fielded;  // Fields vary this copy only.
        // A graph Primitive node's wired Fields replace its private object's (MAT-012b).
        const auto fields = graph_primitive_fields_ && graph_primitive_fields_->primitive == node
            ? sample_graph_primitive_fields(*graph_primitive_fields_, fielded, node_matrix)
            : sample_primitive_fields(eval_context(), document, fielded, node_matrix);
        if (fields.warning) set_nonfatal(*fields.warning);
        const auto paint = base_paint(document, primitive->id);
        const auto append_primitive = [&](const PrimitiveIntent& source, AffineTransform matrix, std::uint32_t index,
                                           std::uint32_t count, const PrimitivePointFields* points) {
          std::optional<EvaluationWarning> local_warning;
          std::vector<PatternGridMember> pattern_members;
          auto item = make_primitive_item(source, paint, artboard, owner,
                                          matrix, update, local_warning, &pattern_members, writes, points);
          if (local_warning) {
            if (source.kind == PrimitiveKind::barcode) {
              set_nonfatal(std::move(*local_warning));
              local_warning.reset();
            } else {
              warning = std::move(local_warning);
            }
          }
          if (item) {
            // A 3D primitive's look is its Material tag, resolved as a glTF slot's is.
            if (source.kind == PrimitiveKind::parametric_3d) {
              auto resolved = document.surface_materials.resolve_object(primitive->id);
              if (!apply_shader_graph(document, primitive->id, trim_frame_, resolved))
                set_nonfatal({node, "Material texture is missing; choose or relink the texture node's Source in "
                                    "the Material graph. Neutral texture values are used.", false});
              item->surface_material = std::make_shared<const ResolvedSurfaceMaterial>(std::move(resolved));
            }
            apply_appearance_program(document, node, *item, &local_warning);
            ++update.appearance_resolutions;
            if (local_warning) set_nonfatal(std::move(*local_warning));
            own_items.reserve(own_items.size() + std::max<std::size_t>(1, pattern_members.size()));
            const auto publish = [&](DrawItem output, std::uint32_t member_index, std::uint32_t member_count) {
              output.member_index = member_index; output.member_count = member_count;
              update_appearance_visual_bounds(output);
              own_items.push_back(std::move(output));
              ++update.scene_items_rebuilt;
            };
            if (pattern_members.empty()) publish(std::move(*item), index, count);
            else for (const auto& member : pattern_members) {
              auto output = *item;
              output.path = member.path;
              if (source.kind == PrimitiveKind::barcode && member.barcode_color >= 0 && member.barcode_color <= 8) {
                constexpr std::array<Color, 8> palette{{
                    {0, 255, 255, 255}, {0, 0, 255, 255}, {255, 0, 255, 255}, {255, 0, 0, 255},
                    {255, 255, 0, 255}, {0, 255, 0, 255}, {0, 0, 0, 255}, {255, 255, 255, 255}}};
                output.color = member.barcode_color == 0 ? source.barcode.read().background
                    : palette[static_cast<std::size_t>(member.barcode_color - 1)];
                for (auto& entry : output.appearance_program.edit()) {
                  if (entry.kind == AppearanceEntryKind::fill) {
                    entry.color = output.color;
                    entry.material = {};
                  }
                }
                // A stroke outlines the symbol's modules, never its background card.
                if (member.barcode_color == 0) {
                  const auto stroke = [](const auto& entry) { return entry.kind == AppearanceEntryKind::stroke; };
                  std::erase_if(output.appearance_program.edit(), stroke);
                  std::erase_if(output.appearance_layers.edit(), stroke);
                  for (auto& style : output.style_program) {
                    std::erase_if(style.entries.edit(), stroke);
                  }
                }
              }
              output.transformed_bounds = transformed_bounds(padded(member.path->bounds,
                  open_primitive(source.kind) ? paint.stroke.value_or(StrokeIntent{}).width*.5 : 0.0), matrix);
              publish(std::move(output), member.index, member.count);
            }
          }
        };
        if (primitive->kind == PrimitiveKind::hypocycloid) {
          const auto members = hypocycloid_members(*primitive);
          auto source = *primitive;
          source.hypocycloid_levels = 1; source.hypocycloid_phase = 0.0;
          for (std::uint32_t index = 0; index < members.size(); ++index) {
            source.radius = members[index].radius; source.hypocycloid_cusps = members[index].cusps;
            const auto level = hypocycloid_level_points(fields, index);  // per point: posed per sample, object space
            append_primitive(level ? *primitive : source, level ? node_matrix : compose(node_matrix, members[index].to_object),
                             index, static_cast<std::uint32_t>(members.size()), level ? &*level : nullptr);
          }
        } else {
          auto sized = artboard_frame_primitive(primitive->kind) ? artboard_sized_primitive(document, *primitive) : *primitive;
          if (const auto assigned = layout_assigned_frame(document, node); assigned && !artboard_frame_primitive(sized.kind)) {
            sized.width = assigned->width; sized.height = assigned->height;
          }
          append_primitive(sized, node_matrix, 0, 1, fields.points.get());
        }
      } else if (const auto *path = document.find_path(node)) {
        std::optional<EvaluationWarning> local_warning;
        auto item = make_path_item(*path, base_paint(document, path->id), artboard, owner, node_matrix, update,
                                   local_warning, writes);
        if (local_warning)
          warning = std::move(local_warning);
        if (item) {
          apply_appearance_program(document, node, *item, &local_warning);
          ++update.appearance_resolutions;
          if (local_warning)
            set_nonfatal(std::move(*local_warning));
          own_items.push_back(std::move(*item));
          ++update.scene_items_rebuilt;
        }
      } else if (document.find_group(node) || document.find_blend(node))
        ++update.group_evaluations;
      if (warning)
        return {};
      // An object whose graph draws an image is drawn by one item running the graph, whatever
      // its geometry is made of (procedural-materials.md 4.1). Groups and instances keep theirs.
      // A bypassed Material draws nothing of its own; its children show instead.
      if (material_bypassed) own_items.clear();
      bool image_carrier{};
      if (!material_bypassed && (!own_items.empty() || !document.find_group(node)))
        if (!document.find_instance(node)) {
          std::optional<EvaluationWarning> image_warning;
          const auto channel = graph_channel_views_.find(node);
          image_carrier = make_graph_image_carrier(document, node, owner, artboard.id, node_matrix, graph_evaluation_,
              own_items, image_warning, channel == graph_channel_views_.end() ? nullptr : &channel->second);
          if (image_warning) set_nonfatal(std::move(*image_warning));
        }
      // A Material whose graph draws consumes its children (read through its graph).
      const bool material_sources = material && image_carrier;
      for (auto& item : own_items) item.paint_visible = node_paint_visible;
      publish_object_selection(document, node, own_items);
      if (own_occurrences.empty()) append_occurrence_items(own_occurrences, own_items.size());

      const auto own_item_count = own_items.size();
      struct LocalModifier final {
        const BendIntent *bend{};
        const GenerateModifierIntent *generate{}, *step{};  // step: the Repeat Step holding it
        std::uint32_t step_index{};  // Steps take turns: of N Steps, Step k runs iterations k, k+N, ...
      };
      std::uint32_t step_count{};
      DrawItemRuns child_runs;
      // Live Fills without children fill this node's own output at their position.
      std::vector<std::pair<Uuid, AffineTransform>> parent_live_fills;
      bool children_translatable = true;
      std::vector<LocalModifier> sibling_modifiers;
      const auto *parent_generate = document.find_generate_modifier(node);
      const bool particle_parent = parent_generate && parent_generate->kind == GenerateModifierKind::particle_system;
      const bool cloner_parent = parent_generate &&
          (clones_child_sources(parent_generate->kind) ||
           parent_generate->kind == GenerateModifierKind::maze || parent_generate->kind == GenerateModifierKind::maze_solution ||
           parent_generate->kind == GenerateModifierKind::morph ||
           parent_generate->kind == GenerateModifierKind::trail ||
           parent_generate->kind == GenerateModifierKind::knife ||
           parent_generate->kind == GenerateModifierKind::packing || parent_generate->kind == GenerateModifierKind::circle_packing || parent_generate->kind == GenerateModifierKind::puzzle || parent_generate->kind == GenerateModifierKind::halftone || parent_generate->kind == GenerateModifierKind::image_trace);
      bool outline_consumes_hidden = parent_generate && parent_generate->enabled &&
          (parent_generate->kind == GenerateModifierKind::path_outline || independent_highlight);
      // Leaf Generate modifiers execute as local modifiers of this node, not geometry children.
      const auto local_generate = [&](const Uuid& child) { return leaf_generate(document, child); };
      // Clone space: this Cloner's sources sample per copy; the shared pass is the identity copy.
      auto clone_plan = parent_generate && clones_child_sources(parent_generate->kind) ? clone_source_plan(document, node, eval_context().clone_space) : std::nullopt;
      const auto selection_sources = cloner_parent ? selection_generator_sources(document, node) : std::vector<Uuid>{};
      if (const auto *children = cloner_parent ? &selection_sources : document.children_of(node)) {
        std::optional<CloneSpaceScope> shared_clone_pass; if (clone_plan) shared_clone_pass.emplace(context_, &clone_plan->shared_link, nullptr);
        const auto collect = [&](const Uuid& child, const GenerateModifierIntent* step, std::uint32_t index) {
          if (const auto *bend = document.find_bend(child); bend && without_inputs(document, bend->children)) {
            if (bend->visibility != Visibility::off) sibling_modifiers.push_back({bend, nullptr, step, index});
          } else if (const auto *generate = local_generate(child); generate && generate->visibility != Visibility::off) {
            sibling_modifiers.push_back({nullptr, generate, step, index});
            outline_consumes_hidden = outline_consumes_hidden || (generate->enabled &&
                (generate->kind == GenerateModifierKind::path_outline || generate->kind == GenerateModifierKind::edge_highlight));
          }
        };
        for (const auto &child : *children) {
          if (const auto *step = repeat_step_of(document, child)) {
            const auto index = step_count++;  // hidden or bypassed Steps keep their turn
            if (step->visibility != Visibility::off) for (const auto& inner : step->children) collect(inner, step, index);
          } else collect(child, nullptr, 0);
        }
        // Particle batches pass only through containers that neither read nor
        // reshape member geometry; every other parent consumes real members.
        const auto* container_group = document.find_group(node);
        const auto* container_object = document.object_of(node);
        const bool batch_passthrough = sibling_modifiers.empty() && !layout && !graph_geometry &&
            !parent_generate && !document.find_bend(node) && !document.find_boolean(node) &&
            !document.find_blend(node) && !document.find_instance(node) &&
            !(container_group && (container_group->composition || container_group->layout ||
                                  container_group->perspective)) &&
            !(container_object && container_object->clip_children);
        const bool collect_hidden = include_hidden || outline_consumes_hidden ||
            (parent_generate && parent_generate->enabled && parent_generate->kind == GenerateModifierKind::point_loom);
        std::uint32_t cloner_source_index{};
        const auto child_parent_of = [&](const Uuid& child) {
          if (cloner_parent && document.parent_of(child) != node) return selection_source_parent(document, node, child, node_matrix);
          const auto* slot = layout ? layout->item(child) : nullptr;
          return slot ? compose(node_matrix, slot->input) : node_matrix;
        };
        for (const auto &child : *children) {
          if (container_group && container_group->particles_3d && container_group->enabled &&
              container_group->particles_3d->role == Particle3DRole::system) break;
          if (graph_geometry) break; // The output replaces this branch; leaf modifiers still apply below.
          if (material_sources) break; // Its graph reads them; they do not draw separately.
          if (document.masks.find(child)) continue; // Masks act on this node's output, never as inputs.
          if (const auto* fill = document.find_group(child); fill && fill->live_paint &&
              (!document.children_of(child) || document.children_of(child)->empty())) {
            // It reads this node's output instead of feeding it (docs/features/fill.md section 6).
            const auto fill_matrix = compose(child_parent_of(child), attachment_local_matrix(document, child));
            parent_live_fills.emplace_back(child, fill_matrix);
            append_empty_parent_proxy(manipulation_proxies, child, owner_override.value_or(child), fill_matrix,
                node_paint_visible && document.visibility_of(child) != Visibility::off);
            continue;
          }
          const auto *bend = document.find_bend(child);
          if ((bend && without_inputs(document, bend->children)) || local_generate(child) || repeat_step_of(document, child)) {
            // These nodes execute as local modifiers, not geometry children.
            append_empty_parent_proxy(manipulation_proxies, child,
                owner_override.value_or(child),
                compose(node_matrix, attachment_local_matrix(document, child)),
                node_paint_visible && document.visibility_of(child) != Visibility::off);
            continue;
          }
          // A Drawing Layer evaluates only its shown drawing (Show Drawing, else the exposure, tweened on in-betweens).
          if (container_group && container_group->drawing_sheet &&
              shown_drawing(*container_group->drawing_sheet, trim_frame_) != child) continue;
          auto parallel = (owner_override || document.parent_of(child) != node) ? std::optional<EvaluatedBranch>{}  // parallel results are authored
                                         : take_parallel(state, parallel_results, child, child_parent_of(child));
          auto evaluated_children = parallel ? std::move(*parallel) : evaluate_node(child, child_parent_of(child),
              owner_override, false, allow_cache && !collect_hidden && document.parent_of(child) == node, collect_hidden, child_paint_visible);
          if (container_group && container_group->drawing_sheet) finish_drawing_cel(evaluated_children, *container_group->drawing_sheet,
              {eval_context(), document, owner_override.value_or(node), node_matrix, trim_frame_, morph_cache_, update, set_nonfatal, warning,
               child_paint_visible}, [&](const Uuid& id) { return evaluate_node(id, child_parent_of(id), owner_override, false, allow_cache && !collect_hidden, collect_hidden, child_paint_visible); });
          if (warning) return {};
          children_translatable = children_translatable && evaluated_children.translatable;
          bool batched{};
          evaluated_children.items.for_each([&](const DrawItem& item, Point) {
            batched = batched || item.particle_batch;
          });
          if (batched && !batch_passthrough) expand_particle_batches(evaluated_children.items.edit());
          if (cloner_parent) {
            generated_sources.push_back(evaluated_children.occurrences);
            for (auto &item : evaluated_children.items.edit()) {
              item.instance_source_index = cloner_source_index;
              item.instance_source_root = child;
            }
            if (clone_plan) clone_plan->add_source(child, child_parent_of(child), collect_hidden);
            ++cloner_source_index;
          }
          append_evaluated_occurrences(child_occurrences, evaluated_children.occurrences, child_runs.size(), 0);
          child_runs.append(std::move(evaluated_children.items));
          manipulation_proxies.insert(manipulation_proxies.end(),
              std::make_move_iterator(
                  evaluated_children.manipulation_proxies.begin()),
              std::make_move_iterator(
                  evaluated_children.manipulation_proxies.end()));
        }
      }
      const auto apply_local_modifiers = [&](std::vector<DrawItem> input) {
        for (const auto &sibling : sibling_modifiers) {
          if (sibling.step && (!sibling.step->enabled || eval_context().repeat.index % step_count != sibling.step_index)) continue;
          if (sibling.bend) {
            if(skip_reference_deformers)continue;
            const auto bend_matrix =
                compose(node_matrix, affine_from(sibling.bend->transform));
            append_bend_mapping(manipulation_proxies, *sibling.bend,
                                bend_matrix);
            input = apply_bend(*sibling.bend, bend_matrix, std::move(input));
            apply_object_output(document, sibling.bend->id, input);
          } else {
            input = ordered_generate_output(*sibling.generate, apply_generate(document, *sibling.generate, artboard, owner,
                compose(node_matrix, affine_from(sibling.generate->transform)), std::move(input), update, warning,
                nonfatal_warning, child_paint_visible && sibling.generate->visibility != Visibility::off, resolve_points,
                sibling.generate->kind == GenerateModifierKind::maze ? resolve_deformed_geometry : resolve_geometry));
            apply_object_output(document, sibling.generate->id, input);
          }
          if (warning) return std::vector<DrawItem>{};
        }
        return input;
      };

      std::vector<DrawItem> items;
      bool pass_through{};
      if (particle_parent && parent_generate->enabled) {
#include "hierarchy_particle_output.inc"
      } else if (graph_geometry) {
        items = apply_local_modifiers(std::move(own_items));
      } else if (const auto *bend = document.find_bend(node)) {
        items = apply_local_modifiers(std::move(child_runs).take());
        if (!warning && !skip_reference_deformers) {
          append_bend_mapping(manipulation_proxies, *bend, node_matrix);
          items = apply_bend(*bend, node_matrix, std::move(items));
        }
      } else if (const auto *generate = document.find_generate_modifier(node)) {
        if (clone_plan && !sibling_modifiers.empty()) clone_plan->shared = DrawItemRuns{child_runs}.take();
        // Repeat runs its leaf chain once per iteration; only the first pass publishes handles.
        const bool repeating = generate->kind == GenerateModifierKind::repeat && generate->enabled;
        items = repeating ? apply_repeat(document, *generate, node_matrix, std::move(child_runs).take(), [&](std::vector<DrawItem> input, bool first) {
            const auto proxies = manipulation_proxies.size(); input = apply_local_modifiers(std::move(input));
            if (!first) { manipulation_proxies.resize(proxies); } return input; }, warning, nonfatal_warning) : apply_local_modifiers(std::move(child_runs).take());
        if (repeating) child_occurrences = {};  // iterations replace the source records
        std::optional<CloneMemberSources> member_sources; std::optional<CloneSpaceScope> generating;
        if (clone_plan) generating.emplace(context_, eval_context().clone_space, &member_sources.emplace(node, [&](const CloneSpaceChain& link, std::uint32_t index) {
          const CloneSpaceScope member_pass(context_, &link, nullptr);
          return clone_plan->member(index, [&](const Uuid& child, AffineTransform parent) {
            const auto walk_member = [&] {
              return std::move(evaluate_node(child, parent, owner_override, false, false, clone_plan->include_hidden, child_paint_visible).items).take();
            };
            // Rows read by ordinal only (data-sources.md 9.7) are reused per copy until the source changes.
            if (!allow_cache || !clone_plan->rows_only(index)) return walk_member();
            return clone_member_items({child, parent, &link, owner_override, clone_plan->include_hidden, child_paint_visible},
                                      [&](bool& storable) {
              const bool warned = warning.has_value() || nonfatal_warning.has_value();
              auto items = walk_member();
              storable = warned == (warning.has_value() || nonfatal_warning.has_value());
              return items;
            });
          }, sibling_modifiers.empty() ? CloneSourcePlan::Leaf{} : CloneSourcePlan::Leaf{[&](std::vector<DrawItem> input) {
            const auto proxies = manipulation_proxies.size();  // per-copy passes publish no handles
            input = apply_local_modifiers(std::move(input)); manipulation_proxies.resize(proxies); return input; }});
        }, clone_plan->roots()));
        if (!warning && time_offset_capture_ && time_offset_capture_->cloner == node) time_offset_capture_->take(items);
        else if (!warning && !repeating) items = ordered_generate_output(*generate, apply_generate(document, *generate,
                                 artboard, owner, node_matrix, std::move(items), update, warning,
                                 nonfatal_warning, node_paint_visible, resolve_points,
                                 generate->kind == GenerateModifierKind::maze
                                     ? resolve_deformed_geometry : resolve_geometry, &child_occurrences, generated_sources),
                                 &child_occurrences);
      } else if (const auto *boolean = document.find_boolean(node)) {
        items = apply_local_modifiers(std::move(child_runs).take());
        if (!warning)
          items = apply_boolean(document, *boolean, artboard, owner,
                                node_matrix, std::move(items), update, warning,
                                nonfatal_warning);
        for (auto& item : items) item.paint_visible = node_paint_visible;
      } else if (const auto* blend = document.find_blend(node)) {
        items = apply_local_modifiers(std::move(child_runs).take());
        if (!warning)
          items = apply_blend(
              *blend, node_matrix, std::move(items), std::nullopt, {}, nullptr, nullptr);
        for (auto& item : items) item.paint_visible = node_paint_visible;
      } else if (const auto* group = document.find_group(node); group && !group->composition) {
        // A plain group publishes its children's runs without copying them.
        pass_through = sibling_modifiers.empty() && !group->dimension && !group->perspective && !document.physics.fluid(node) && !group->live_paint;
        if (!pass_through) {
          items = apply_local_modifiers(std::move(child_runs).take());
#include "hierarchy_perspective_plane.inc"
          if (group->live_paint && group->enabled && !warning) items = apply_live_paint(document, *group, artboard, owner, node_matrix, std::move(items), nonfatal_warning);
          if (group->dimension && !dimension_reference) { auto output = make_dimension_items(document, *group, artboard, owner, node_matrix, update, nonfatal_warning, resolve_dimension_geometry, dimension_reference); items.insert(items.end(), std::make_move_iterator(output.begin()), std::make_move_iterator(output.end())); }
        }
      } else {
        items = apply_local_modifiers(std::move(own_items));
        if (warning)
          return {};
        auto child_items = std::move(child_runs).take();
        if (const auto* object = document.object_of(node);
            object && object->enabled && object->clip_children) {
          auto clip = std::make_shared<EvaluatedShapeClip>();
          std::optional<Rect> bounds;
          for (const auto& item : items) if (item.path) {
            clip->paths.push_back({item.path, item.world_matrix});
            const auto b = transformed_bounds(item.path->bounds, item.world_matrix);
            bounds = bounds ? united(*bounds, b) : b;
          }
          clip->bounds = bounds.value_or(Rect{});
          ObjectCompositeScope scope{node, 1.0, BlendMode::pass_through};
          scope.shape_clip = std::move(clip);
          for (auto& item : child_items)
            if (!item.ignore_ancestor_clips && item.ignore_parent_clip != node)
              // Keep descendant opacity/isolation outside masks so an escaping
              // sibling does not split and recomposite its enclosing group.
              item.composite_scopes.push_back(scope);
        }
        items.insert(items.end(), std::make_move_iterator(child_items.begin()),
                     std::make_move_iterator(child_items.end()));
      }
      if(const auto* fluid=document.physics.fluid(node);fluid&&fluid->enabled) {
        const auto found=std::ranges::find(physics_fluids_,node,&PhysicsFluidFrame::owner);
        if(found!=physics_fluids_.end())try {
          next.point_sources[node]=fluid_points(document,*found);
          std::shared_ptr<const CanonicalPath> surface;
          const auto* board=document.find_artboard(found->artboard);const auto* world=document.physics.physics_world(found->artboard);
          if(fluid->display!=FluidDisplay::particles&&board&&world) {
            const FluidSurfaceKey key{node,physics_definitions_.get(),std::int64_t(found->first_tick),std::int64_t(found->last_tick),
                found->blend,fluid->surface_smoothing,fluid->surface_tolerance,board->width,board->height,world->units_per_meter,
                fluid_surface_weight(*fluid,*found),fluid->grain_scale};
            const auto at=std::ranges::find(fluid_surfaces_,key,&std::pair<FluidSurfaceKey,std::shared_ptr<const CanonicalPath>>::first);
            if(at!=fluid_surfaces_.end())surface=at->second;
            else {
              surface=std::make_shared<const CanonicalPath>(fluid_metric_surface(document,*fluid,*found));
              constexpr std::size_t budget=48*1024*1024;
              const auto bytes=sizeof(CanonicalPath)+surface->elements.capacity()*sizeof(surface->elements.front());
              fluid_surfaces_.emplace_back(key,surface);fluid_surface_bytes_+=bytes;
              while(fluid_surface_bytes_>budget&&fluid_surfaces_.size()>1) {
                const auto& old=*fluid_surfaces_.front().second;
                fluid_surface_bytes_-=sizeof(CanonicalPath)+old.elements.capacity()*sizeof(old.elements.front());
                fluid_surfaces_.pop_front();
              }
            }
          }
          // Every channel is built once any fill reads one, so switching channels never waits.
          FluidDataGrid data;const bool data_fill=requested_data_gradient_channels(document,node,items)&&board&&world;
          if(data_fill&&!fluid->record_data)set_nonfatal({node,"Data gradients need Data Gradient Data on this fluid tag",false});
          else if(data_fill)data=cached_fluid_data_grid(fluid_data_grids_,fluid_data_bytes_,
              FluidDataKey{node,physics_definitions_.get(),std::int64_t(found->first_tick),std::int64_t(found->last_tick),found->blend,
              board->width,board->height,world->units_per_meter,fluid->cell_size,fluid->data_detail,fluid->data_smoothing},
              [&]{return fluid_data_grid(document,*fluid,*found,kAllDataGradientChannels);});
          items=fluid_draw_items(document,*fluid,*found,owner,node_matrix,node_paint_visible,surface.get(),items,&data);
        } catch(const std::exception& error) {warning=EvaluationWarning{node,error.what()};}
      }
      if (!parent_live_fills.empty() && !warning) {
        if (pass_through) {
          items = std::move(child_runs).take();
          pass_through = false;
        }
        std::vector<DrawItem> regions;
        for (const auto& [id, fill_matrix] : parent_live_fills) {
          const auto* fill = document.find_group(id);
          const auto shown = document.visibility_of(id).value_or(Visibility::off);
          if (!fill || !fill->enabled || shown == Visibility::off || (shown == Visibility::inherit && !child_paint_visible))
            continue;
          auto output = live_fill_items(document, *fill, artboard, owner_override.value_or(id), fill_matrix, items,
                                        nonfatal_warning);
          regions.insert(regions.end(), std::make_move_iterator(output.begin()), std::make_move_iterator(output.end()));
        }
        // Drawn under the output whose faces they fill.
        if (!regions.empty()) {
          EvaluatedOccurrences shifted;
          append_evaluated_occurrences(shifted, child_occurrences, regions.size(), 0);
          child_occurrences = std::move(shifted);
          items.insert(items.begin(), std::make_move_iterator(regions.begin()), std::make_move_iterator(regions.end()));
          children_translatable = false;
        }
      }
      bool translatable = children_translatable && sibling_modifiers.empty() &&
          !graph_geometry && translatable_node(document, node) &&
          !physics_deformed_paths_.contains(node.text()) &&
          std::ranges::all_of(items, translatable_draw_item);
      DrawItemRuns branch_items = pass_through ? std::move(child_runs) : DrawItemRuns{std::move(items)};
      if (object_output_applies(document, node)) apply_object_output(document, node, branch_items.edit());
      // Capture this node's evaluated branch before any procedural parent can
      // replace it. This single boundary covers geometry, groups, Booleans,
      // deformers, Generate nodes, and future hierarchy evaluators.
      bool paint_visible{};
      branch_items.for_each([&](const DrawItem& item, Point) { paint_visible = paint_visible || item.paint_visible; });
      if (document.physics.find_physics_force(node)) {
        manipulation_proxies.push_back({owner,{-24,-24,48,48},node_matrix,{}});
      } else if (!branch_items.empty()) {
        const auto node_inverse = inverse(node_matrix);
        std::optional<Rect> proxy_bounds;
        std::vector<ModifierMapping> mappings;
        if (node_inverse) branch_items.for_each([&](const DrawItem& item, Point offset) {
          for (const auto& mapping : item.modifier_mappings)
            if (std::ranges::find(mappings, mapping) == mappings.end()) mappings.push_back(mapping);
          if (!item.paint_visible) return;
          auto world = item.world_matrix;
          world.tx += offset.x;
          world.ty += offset.y;
          const Rect local = transformed_bounds(item.local_bounds, compose(*node_inverse, world));
          proxy_bounds = proxy_bounds ? united(*proxy_bounds, local) : local;
        });
        if (proxy_bounds)
          manipulation_proxies.push_back(
              {owner, *proxy_bounds, node_matrix, std::move(mappings)});
      }
      if (!(document.find_group(node) && document.find_group(node)->alembic_proxy) && !paint_visible)
        append_empty_parent_proxy(manipulation_proxies, node, owner,
                                  node_matrix, node_paint_visible);
      append_evaluated_occurrences(own_occurrences, child_occurrences, own_item_count, 0);
      if (node_paint_visible && document.enabled_of(node).value_or(true)) try {
        // Histories read the authored frame source only while evaluating its sampled document.
        const Particle3DHistorySource history{animation_document_ && &document == &*animation_document_ ?
            particle_history_document_ : nullptr, particle_derived_owners_, image_resolver()};
        if (auto particles = particle_3d_frame(document, node, trim_frame_, history)) {
          own_occurrences.emplace_back(Layer3DPaintCommand{Layer3DPaintOperation::draw_particles, 0, kLayer3DNoIndex, std::move(particles)});
          translatable = false;
        } else if (auto splats = gaussian_splat_frame(document, node, trim_frame_)) {
          own_occurrences.emplace_back(Layer3DPaintCommand{Layer3DPaintOperation::draw_particles, 0, kLayer3DNoIndex, std::move(splats)});
          translatable = false;
        } } catch(const std::exception& error) { warning=EvaluationWarning{node,error.what()}; }
      // Leaf output commands were retained before own_items was consumed.
      if (own_occurrences.empty()) append_occurrence_items(own_occurrences, branch_items.size());
      complete_node_occurrences(own_occurrences, document, node, artboard.id,
          owner == node ? node_matrix : document.world_matrix(node).value_or(node_matrix), branch_items.size(), node_paint_visible);
      EvaluatedBranch branch{std::move(branch_items), std::move(manipulation_proxies), translatable, 0, std::move(own_occurrences)};
#include "hierarchy_perspective_accept.inc"
      apply_character_draw_order(document, node, branch);  // GAME-035: a character's parts in Draw Order
      apply_composite_scope(branch);
      if (capture_root) {
        std::size_t elements{};
        branch.items.for_each([&](const DrawItem& item, Point) { if (item.path) elements += item.path->elements.size(); });
        if (branch.items.size() > 4096 || elements > 1000000) {
          warning = EvaluationWarning{node, "Collapse output exceeds its 4096-curve / 1000000-element command budget", false};
          return {};
        }
      }
      // A warning can prevent caching the new result, but must not leave an
      // older result available when a drag ends and its dirty list is empty.
      const bool cacheable = warning_scope.cacheable();
      if (allow_cache && !cacheable) drop_subtree_entry(node, writes);
      if (allow_cache && cacheable) {
        auto& cached = subtree_entry(node, writes);
        cached.warning = nonfatal_warning;
        cached.generation = branch.cache_generation = next_subtree_generation();
        cached.parent_matrix = parent_matrix;
        cached.structural_fingerprint = structure_fingerprint;
        cached.translatable = branch.translatable;
        cached.manipulation_proxies = branch.manipulation_proxies;
        cached.occurrences = branch.occurrences;
        cached.occurrence_world = cached_occurrence_world(branch.occurrences, document, node);
        if (!root_graph_buffer) {
          // Shared, not copied: ancestors and later hits reference these runs.
          cached.runs = branch.items.runs();
        } else {
          // A pooled graph population is copied into the entry's retained
          // storage, so its nested storage is reused and the pool keeps its array.
          auto& retained = cached.runs.size() == 1 && !cached.runs.front().items.shared()
              ? cached.runs.front().items.edit() : cached.runs.emplace_back().items.edit();
          const auto& population = branch.items.edit();
          // Release a substantially reduced population rather than retaining the
          // largest Cloner ever played in this branch indefinitely.
          if (population.size() < retained.capacity() / 2) retained = std::vector<DrawItem>(population);
          else retained = population;
          cached.runs.erase(cached.runs.begin(), cached.runs.end() - 1);
          cached.runs.back().offset = {};
        }
      }
      if (root_graph_buffer) {
        // After moving the completed branch into the publication, recycle only
        // its emptied temporary array; the pool never retains live geometry.
        auto& population = branch.items.edit();
        if (cached_items_target->empty() && cached_items_target->capacity() < population.size())
          cached_items_target->swap(population);
        else
          cached_items_target->insert(cached_items_target->end(),
              std::make_move_iterator(population.begin()), std::make_move_iterator(population.end()));
        root_graph_buffer->edit().swap(population);
        branch.items = {};
      }
      return branch;
    };
#include "drawing_onion_evaluation.inc"
