    const auto continuous_sources = [](const DrawItem& left, const DrawItem& right) {
      const auto single_fill = [](const DrawItem& item) {
        return item.path && item.style_program.empty() && item.appearance_layers.empty() &&
            std::ranges::count(item.path->elements, PathVerb::move, &PathElement::verb) == 1 &&
            item.appearance_program.size() == 1 &&
            item.appearance_program.front().kind == AppearanceEntryKind::fill;
      };
      return single_fill(left) && single_fill(right) &&
          std::ranges::count(left.path->elements, PathVerb::close, &PathElement::verb) ==
              std::ranges::count(right.path->elements, PathVerb::close, &PathElement::verb);
    };
    const auto blend_edge_displacement = [](Rect a, Rect b) {
      const std::array<Point, 4> left{{{a.x, a.y}, {a.x + a.width, a.y},
          {a.x, a.y + a.height}, {a.x + a.width, a.y + a.height}}};
      const std::array<Point, 4> right{{{b.x, b.y}, {b.x + b.width, b.y},
          {b.x, b.y + b.height}, {b.x + b.width, b.y + b.height}}};
      double result{};
      for (std::size_t index = 0; index < left.size(); ++index)
        result = std::max(result, std::hypot(left[index].x - right[index].x,
                                           left[index].y - right[index].y));
      return result;
    };
    const auto blend_interval_count = [](double count) -> std::optional<std::size_t> {
      if (!std::isfinite(count) || count < 0.0 || count > 999.0) return std::nullopt;
      return std::max<std::size_t>(1, static_cast<std::size_t>(count));
    };
    // `spline` carries the Shape/Color Spline tangents of one segment of a
    // three-or-more-source Blend; null keeps the pair linear.
    std::function<std::vector<DrawItem>(const BlendIntent&, AffineTransform,
        std::vector<DrawItem>, std::optional<double>, std::optional<std::size_t>,
        const BlendSegmentSpline*, const BlendRangeContext*)> apply_blend;
    apply_blend = [&](const BlendIntent& blend, AffineTransform blend_matrix,
                      std::vector<DrawItem> items,
                      std::optional<double> spacing_extent,
                      std::optional<std::size_t> interval_override,
                      const BlendSegmentSpline* spline,
                      const BlendRangeContext* range_context) {
      if (!blend.enabled) return items;
      std::vector<Uuid> sources;
      sources.reserve(blend.children.size());
      for (const auto& child : blend.children) {
        const auto kind = document.node_kind(child);
        if (kind && is_blend_source_kind(*kind))
          sources.push_back(child);
      }
      const auto fallback = [&](std::string detail) {
        const auto previous = blend_last_valid_.find(blend.id);
        const bool stale = previous != blend_last_valid_.end();
        set_nonfatal({blend.id, std::move(detail), stale});
        if (!stale) return items;
        auto output = previous->second;
        for (auto& item : output) item.stale = true;
        return output;
      };
      const auto move_member = [&](DrawItem& item, AffineTransform delta) {
        item.world_matrix = compose(delta, item.world_matrix);
        item.transform = decompose(item.world_matrix).value_or(TransformIntent{});
        item.transformed_bounds = transformed_bounds(item.local_bounds, item.world_matrix);
        for (auto& entry : item.appearance_program)
          entry.mapping_world = compose(delta, entry.mapping_world);
        for (auto& layer : item.appearance_layers)
          layer.mapping_world = compose(delta, layer.mapping_world);
        for (auto& style : item.style_program)
          for (auto& entry : style.entries)
            entry.mapping_world = compose(delta, entry.mapping_world);
        for (auto& scope : item.composite_scopes)
          if (scope.clip || scope.shape_clip) scope.clip_to_world = compose(delta, scope.clip_to_world);
        item.continuous_blend_owner.reset();
        item.continuous_blend_path.reset();
        update_appearance_visual_bounds(item);
      };
      const auto apply_effectors = [&](std::vector<DrawItem> output,
                                       std::string& diagnostic,
                                       std::vector<std::vector<DrawItem>>* members = nullptr)
          -> std::optional<std::vector<DrawItem>> {
        if (blend.effectors.empty() || output.empty()) return output;
        const auto blend_inverse = inverse(blend_matrix);
        if (!blend_inverse) {
          diagnostic = "Blend Effector space cannot be inverted";
          return std::nullopt;
        }
        std::vector<AffineTransform> placements;
        std::vector<std::uint32_t> identities;
        placements.reserve(output.size());
        identities.reserve(output.size());
        for (std::size_t index = 0; index < output.size(); ++index) {
          placements.push_back(compose(*blend_inverse, output[index].world_matrix));
          identities.push_back(static_cast<std::uint32_t>(index));
        }
        std::uint32_t population_hash = 2166136261u;
        for (const unsigned char character : blend.id.text()) {
          population_hash ^= character;
          population_hash *= 16777619u;
        }
        const bool baseline_requested = std::ranges::any_of(
            blend.effectors, [&](const EffectorAssignment& assignment) {
              const auto* effector = document.find_effector(assignment.effector_id);
              return effector && effector->enabled && assignment.strength != 0.0 &&
                  assignment.member_anchor == GeneratedMemberAnchor::baseline;
            });
        if (baseline_requested && std::ranges::any_of(output, [](const DrawItem& item) {
              return !item.text_layout || item.text_layout->lines.empty();
            }))
          set_nonfatal({blend.id,
              "Baseline member pivot requires Text; non-Text copies use Pivot",
              false});
        const GeneratorEffectorContext context{
            blend.effectors, {}, static_cast<std::int32_t>(population_hash),
            [](std::uint32_t, std::uint32_t) { return 0U; },
            [&output](std::uint32_t occurrence, std::uint32_t,
                      GeneratedMemberAnchor anchor) {
              if (occurrence >= output.size()) return Point{};
              const auto& item = output[occurrence];
              std::optional<double> baseline;
              if (item.text_layout && !item.text_layout->lines.empty())
                baseline = item.text_layout->lines.front().baseline;
              return resolve_generated_member_anchor(item.local_bounds,
                                                     baseline, anchor);
            }};
        auto effected = evaluate_generator_effectors(
            eval_context(), document, context, *blend_inverse, placements, identities, 1,appearance_probe_resolver(document,blend.id),trim_frame_/document.timeline(artboard.id).fps,sound_audio_resolver());
        if (effected.warning) {
          diagnostic = *effected.warning;
          if (!effected.complete) return std::nullopt;
          set_nonfatal({blend.id, *effected.warning, false});
        }
        const bool active = std::ranges::any_of(
            blend.effectors, [&](const EffectorAssignment& assignment) {
              const auto* effector = document.find_effector(
                  assignment.effector_id);
              return effector && effector->enabled && assignment.strength != 0.0;
            });
        std::vector<DrawItem> result;
        result.reserve(effected.occurrences.size());
        for (const auto& occurrence : effected.occurrences) {
          if (occurrence.occurrence_index >= output.size()) continue;
          if (members) {
            const auto index = occurrence.occurrence_index;
            const auto before = inverse(output[index].world_matrix);
            if (!before) { diagnostic = "Blend member transform cannot be inverted"; return std::nullopt; }
            const auto delta = compose(compose(blend_matrix, occurrence.transform), *before);
            for (auto& member : (*members)[index]) {
              move_member(member, delta);
              apply_effector_appearance(member, occurrence);
              update_appearance_visual_bounds(member);
              result.push_back(std::move(member));
            }
            continue;
          }
          auto item = std::move(output[occurrence.occurrence_index]);
          item.world_matrix = compose(blend_matrix, occurrence.transform);
          item.transform = decompose(item.world_matrix).value_or(TransformIntent{});
          item.transformed_bounds = transformed_bounds(
              item.local_bounds, item.world_matrix);
          for (auto& entry : item.appearance_program)
            entry.mapping_world = item.world_matrix;
          apply_effector_appearance(item, occurrence);
          update_appearance_visual_bounds(item);
          item.instance_index = occurrence.occurrence_index;
          if (active) {
            item.continuous_blend_owner.reset();
            item.continuous_blend_path.reset();
          }
          result.push_back(std::move(item));
        }
        diagnostic.clear();
        return result;
      };
      const auto apply_generator_appearance = [&](std::vector<DrawItem>& output) {
        for (auto& item : output) {
          DrawItem resolved = item;
          std::optional<EvaluationWarning> appearance_warning;
          apply_appearance_program(
              document, blend.id, resolved, &appearance_warning);
          // build_filter_layer_scopes applies combined effects to the whole output.
          if (blend.combine_effects && !resolved.style_program.empty()) {
            auto& styles = resolved.style_program.edit();
            for (auto& style : styles) style.effects.clear();
            std::erase_if(styles, [](const auto& style) { return style.entries.empty(); });
          }
          item.appearance_program.insert(item.appearance_program.end(),
              std::make_move_iterator(resolved.appearance_program.begin()),
              std::make_move_iterator(resolved.appearance_program.end()));
          item.style_program.insert(item.style_program.end(),
              std::make_move_iterator(resolved.style_program.begin()),
              std::make_move_iterator(resolved.style_program.end()));
          if (!resolved.appearance_program.empty() ||
              !resolved.style_program.empty()) {
            item.continuous_blend_owner.reset();
            item.continuous_blend_path.reset();
          }
          update_appearance_visual_bounds(item);
          if (appearance_warning && !nonfatal_warning)
            nonfatal_warning = std::move(appearance_warning);
        }
      };
      const auto spine_length = [&]() -> std::optional<double> {
        if (!blend.spine) return std::nullopt;
        const auto path = evaluated_curve_reference(eval_context(), document, *blend.spine, {}, quality_);
        if (!path) return std::nullopt;
        const auto table = geometry::build_arc_length_table(*path, quality_);
        if (table.contours.empty() || table.contours.front().length <= 0.0)
          return std::nullopt;
        return table.contours.front().length;
      };
      const auto apply_spine = [&](std::vector<DrawItem>& output,
                                   const std::vector<BlendRangeSample>& steps) {
        if (!blend.spine) return true;
        if (steps.size() != output.size()) return false;
        const auto path = evaluated_curve_reference(eval_context(), document, *blend.spine, {}, quality_);
        if (!path) return false;
        const auto table = geometry::build_arc_length_table(*path, quality_);
        if (table.contours.empty() || table.contours.front().length <= 0.0)
          return false;
        for (std::size_t index = 0; index < output.size(); ++index) {
          double progress = steps[index].place;
          if (blend.reverse_spine) progress = 1.0 - progress;
          const auto coordinate = geometry::path_coordinate_at(table, 0, progress);
          if (coordinate.degenerate ||
              coordinate.segment >= table.contours.front().segments.size())
            return false;
          auto matrix = output[index].world_matrix;
          if (blend.align == BlendAlign::path) {
            const auto& cubic = table.contours.front().segments[coordinate.segment].cubic;
            const double t = coordinate.parameter;
            const double u = 1.0 - t;
            const Point tangent{
                3.0 * u * u * (cubic[1].x - cubic[0].x) +
                    6.0 * u * t * (cubic[2].x - cubic[1].x) +
                    3.0 * t * t * (cubic[3].x - cubic[2].x),
                3.0 * u * u * (cubic[1].y - cubic[0].y) +
                    6.0 * u * t * (cubic[2].y - cubic[1].y) +
                    3.0 * t * t * (cubic[3].y - cubic[2].y)};
            const double angle = std::atan2(tangent.y, tangent.x) +
                (blend.reverse_spine ? std::numbers::pi : 0.0);
            const double cosine = std::cos(angle), sine = std::sin(angle);
            matrix = {cosine * matrix.a - sine * matrix.b,
                      sine * matrix.a + cosine * matrix.b,
                      cosine * matrix.c - sine * matrix.d,
                      sine * matrix.c + cosine * matrix.d,
                      matrix.tx, matrix.ty};
          }
          const Point pivot{output[index].local_bounds.x +
                                output[index].local_bounds.width * 0.5,
                            output[index].local_bounds.y +
                                output[index].local_bounds.height * 0.5};
          matrix.tx = coordinate.point.x - matrix.a * pivot.x - matrix.c * pivot.y;
          matrix.ty = coordinate.point.y - matrix.b * pivot.x - matrix.d * pivot.y;
          output[index].world_matrix = matrix;
          output[index].transform = decompose(matrix).value_or(TransformIntent{});
          output[index].transformed_bounds = transformed_bounds(
              output[index].local_bounds, matrix);
          for (auto& entry : output[index].appearance_program)
            entry.mapping_world = matrix;
          update_appearance_visual_bounds(output[index]);
        }
        return true;
      };
      if (sources.size() < 2 || !blend.source_a || !blend.source_b) {
        set_nonfatal({blend.id, "Blend requires at least two geometry sources", false});
        return items;
      }
      std::vector<std::vector<const DrawItem*>> source_members;
      for (const auto& source : sources)
        source_members.push_back(collect_blend_source_items(document, source, items));
      if (std::ranges::any_of(source_members, [](const auto& members) { return members.empty(); }))
        return fallback("Blend source has no evaluated vector geometry");
      const BlendRange range = blend_range_of(blend);
      const bool ranged = !blend_range_is_default(range);
      const BlendRangeSpan range_span = range_context ? range_context->span : BlendRangeSpan{};
      // A mapped Blend without a spine moves each step along the curve through its
      // source centers, keeping the shape and paint of its place in the transition.
      std::optional<BlendRangeCenterPath> own_center_path;
      if (!range_context && ranged && range.map_full && !blend.spine) {
        const auto center_inverse = inverse(blend_matrix);
        if (!center_inverse) return fallback("Blend transform cannot be inverted");
        std::vector<Point> centers;
        std::vector<AffineTransform> relative;
        bool single_members = true;
        for (const auto& members : source_members) {
          std::optional<Rect> bounds;
          for (const auto* member : members) {
            const auto local = transformed_bounds(member->local_bounds,
                compose(*center_inverse, member->world_matrix));
            bounds = bounds ? united(*bounds, local) : local;
          }
          centers.push_back({bounds->x + bounds->width * 0.5, bounds->y + bounds->height * 0.5});
          relative.push_back(compose(*center_inverse, members.front()->world_matrix));
          single_members = single_members && members.size() == 1;
        }
        auto spline_segments = single_members && sources.size() > 2
            ? blend_shape_spline(relative, centers, blend.shape_spline)
            : std::vector<BlendShapeSplineSegment>{};
        own_center_path.emplace(std::move(centers), std::move(spline_segments));
      }
      const BlendRangeCenterPath* center_path = range_context ? range_context->centers
          : own_center_path ? &*own_center_path : nullptr;
      const auto range_shift = [&](const BlendRangeSample& step, BlendRangeSpan span) {
        const double shape_t = step.t <= 0.0 ? 0.0 : step.t >= 1.0 ? 1.0
            : blend_profile_progress(blend.shape_profile, step.t);
        const double chain = span.start + (span.end - span.start) * shape_t;
        const Point to = center_path->at(blend_range_mapped_place(range, chain, step.cell));
        const Point from = center_path->at(chain);
        const double x = to.x - from.x;
        const double y = to.y - from.y;
        return AffineTransform{1.0, 0.0, 0.0, 1.0,
            blend_matrix.a * x + blend_matrix.c * y,
            blend_matrix.b * x + blend_matrix.d * y};
      };
#include "hierarchy_blend_groups.inc"
      if (sources.size() > 2) {
        // Shape and Color Splines give every segment the tangents of the whole
        // source chain, so steps pass smoothly through the middle sources.
        std::vector<BlendShapeSplineSegment> shape_spline;
        std::vector<BlendColorSplineSegment> item_color_spline;
        std::vector<const std::vector<EvaluatedAppearanceEntry>*> key_paints;
        const auto chain_inverse = inverse(blend_matrix);
        std::vector<const DrawItem*> keys;
        for (const auto& source : sources) {
          const auto members = collect_blend_source_items(document, source, items);
          keys.push_back(members.empty() ? nullptr : members.front());
        }
        if (chain_inverse && std::ranges::all_of(keys, [](const DrawItem* key) { return key && key->path; })) {
          std::vector<AffineTransform> relative;
          std::vector<Point> centers;
          std::vector<Color> colors;
          for (const auto* key : keys) {
            relative.push_back(compose(*chain_inverse, key->world_matrix));
            const auto& bounds = key->path->bounds;
            centers.push_back(transform_point(relative.back(),
                {bounds.x + bounds.width * 0.5, bounds.y + bounds.height * 0.5}));
            colors.push_back(key->color);
            key_paints.push_back(&key->appearance_program.view());
          }
          shape_spline = blend_shape_spline(relative, centers, blend.shape_spline);
          item_color_spline = blend_color_spline(
              colors, blend.color_space, blend.longest_hue_route, blend.color_spline);
        }
        std::vector<DrawItem> output;
        for (std::size_t pair_index = 0;
             pair_index + 1 < sources.size(); ++pair_index) {
          BlendSegmentSpline segment_spline;
          if (pair_index < shape_spline.size()) segment_spline.shape = shape_spline[pair_index];
          if (pair_index < item_color_spline.size()) segment_spline.item_color = item_color_spline[pair_index];
          if (key_paints.size() == sources.size())
            segment_spline.paints = blend_appearance_color_splines(key_paints, pair_index,
                blend.color_space, blend.longest_hue_route, blend.color_spline);
          BlendIntent pair = blend;
          pair.id = Uuid{pair.id.text() + "-pair-" + std::to_string(pair_index)};
          pair.children = {sources[pair_index], sources[pair_index + 1]};
          pair.effectors.clear();
          pair.source_a = pair.children[0];
          pair.source_b = pair.children[1];
          pair.start_anchor_a.reset(); pair.start_anchor_b.reset();
          pair.start_index_a = pair.start_index_b = 0;
          pair.segment_pairs.clear();
          const auto pair_item = [&](const Uuid& source) -> const DrawItem* {
            const auto members = collect_blend_source_items(document, source, items);
            return members.empty() ? nullptr : members.front();
          };
          const auto* pair_left = pair_item(*pair.source_a);
          const auto* pair_right = pair_item(*pair.source_b);
          std::string pair_diagnostic;
          const auto correspondence = pair_left && pair_right &&
                  pair_left->path && pair_right->path
              ? infer_blend_correspondence(
                    *pair_left->path, *pair_right->path, &pair_diagnostic)
              : std::optional<BlendContourCorrespondence>{};
          if (!correspondence)
            return fallback(pair_diagnostic.empty()
                ? "Adjacent Blend source correspondence is unavailable"
                : pair_diagnostic);
          pair.start_index_a = static_cast<std::uint32_t>(
              correspondence->source_a_start);
          pair.start_index_b = static_cast<std::uint32_t>(
              correspondence->source_b_start);
          pair.reverse_a = correspondence->source_a_reversed ^ blend.reverse_a;
          pair.reverse_b = correspondence->source_b_reversed ^ blend.reverse_b;
          pair.reverse_stacking = false;
          pair.spine.reset();
          const auto length = spine_length();
          const double pair_count = static_cast<double>(sources.size() - 1);
          std::vector<BlendRangeSample> pair_steps;
          const BlendRangeContext pair_context{
              {pair_index / pair_count, (pair_index + 1.0) / pair_count},
              center_path, &pair_steps};
          auto generated = apply_blend(
              pair, blend_matrix, items,
              length ? std::optional<double>{*length / pair_count} : std::nullopt,
              {}, &segment_spline, &pair_context);
          if (!ranged && generated.size() < 2)
            return fallback("Adjacent Blend sources could not be evaluated");
          if (generated.empty()) continue;  // The window misses this pair.
          const bool continuous_pair = generated.front().continuous_blend_owner &&
              generated.back().continuous_blend_owner;
          if (!apply_spine(generated, pair_steps))
            return fallback("Blend replacement spine is missing or unsampleable");
          const bool shares_key = pair_steps.empty() || pair_steps.front().t <= 0.0;
          if (!output.empty() && !continuous_pair && shares_key) generated.erase(generated.begin());
          for (auto& item : generated)
            if (item.generated_instance) item.owner = item.source = blend.id;
          output.insert(output.end(), std::make_move_iterator(generated.begin()),
                        std::make_move_iterator(generated.end()));
          constexpr std::size_t budget = 1000;
          if (output.size() > budget)
            return fallback("Blend output exceeds its evaluation budget");
        }
        for (std::size_t index = 0; index < output.size(); ++index)
          if (output[index].generated_instance)
            output[index].instance_index = static_cast<std::uint32_t>(index);
        std::string effector_diagnostic;
        auto effected = apply_effectors(std::move(output), effector_diagnostic);
        if (!effected) return fallback(effector_diagnostic);
        output = std::move(*effected);
        apply_generator_appearance(output);
        if (blend.reverse_stacking) std::ranges::reverse(output);
        sort_generated_members(output, blend.draw_order, blend.draw_order_seed, true);
        blend_last_valid_[blend.id] = output;
        return output;
      }
      const auto source_item = [&](const Uuid& source) -> const DrawItem* {
        const auto members = collect_blend_source_items(document, source, items);
        return members.empty() ? nullptr : members.front();
      };
      const auto* left_item = source_item(*blend.source_a);
      const auto* right_item = source_item(*blend.source_b);
      if (!left_item || !right_item || !left_item->path || !right_item->path)
        return fallback("Blend requires two evaluated geometry sources");
      if (!left_item->style_program.empty() || !right_item->style_program.empty() ||
          !left_item->appearance_layers.empty() || !right_item->appearance_layers.empty())
        return fallback("Blend source style stacks are not yet compatible");
      std::size_t left_start = blend.start_index_a;
      std::size_t right_start = blend.start_index_b;
      const auto* left_path = document.find_path(*blend.source_a);
      const auto* right_path = document.find_path(*blend.source_b);
      if (left_path && right_path && blend.start_anchor_a && blend.start_anchor_b &&
          left_path->contours.size() == 1 && right_path->contours.size() == 1) {
        const auto anchor_index = [](const PathContourIntent& contour,
                                     const Uuid& anchor)
            -> std::optional<std::size_t> {
          const auto found = std::ranges::find(contour.anchors, anchor,
                                               &PathAnchorIntent::id);
          return found == contour.anchors.end() ? std::nullopt
              : std::optional<std::size_t>{static_cast<std::size_t>(
                    found - contour.anchors.begin())};
        };
        const auto stable_left = anchor_index(
            left_path->contours[0], *blend.start_anchor_a);
        const auto stable_right = anchor_index(
            right_path->contours[0], *blend.start_anchor_b);
        if (!stable_left || !stable_right)
          return fallback("Blend start-anchor correspondence is stale");
        left_start = *stable_left;
        right_start = *stable_right;
      }
      const auto blend_inverse = inverse(blend_matrix);
      if (!blend_inverse) {
        warning = EvaluationWarning{blend.id, "Blend transform cannot be inverted", true};
        return std::vector<DrawItem>{};
      }
      const auto left_relative = compose(*blend_inverse, left_item->world_matrix);
      const auto right_relative = compose(*blend_inverse, right_item->world_matrix);
      const auto interpolated_transform = [&](double t) {
        return interpolate_blend_transform(left_relative, right_relative, t);
      };
      const double source_extent = blend_edge_displacement(
          left_item->transformed_bounds, right_item->transformed_bounds);
      const double extent = spacing_extent.value_or(
          blend.spine ? spine_length().value_or(source_extent) : source_extent) *
          blend_range_extent_scale(range);
      const bool continuous_surface = continuous_sources(*left_item, *right_item);
      std::optional<std::size_t> requested_intervals{static_cast<std::size_t>(blend.intermediate_count) + 1};
      if (blend.spacing_mode == BlendSpacingMode::specified_distance)
        requested_intervals = blend_interval_count(std::ceil(extent / blend.distance));
      else if (blend.spacing_mode == BlendSpacingMode::smooth_color) {
        const double appearance = blend_appearance_difference(
            left_item->appearance_program, right_item->appearance_program);
        requested_intervals = blend_interval_count(continuous_surface
            ? std::ceil(appearance / 0.08) + std::ceil(extent / 64.0)
            : std::ceil(appearance * 255.0) + std::ceil(extent / 2.0));
      }
      if (interval_override) requested_intervals = *interval_override;
      constexpr std::size_t interval_budget = 999;
      if (!requested_intervals || *requested_intervals > interval_budget)
        return fallback("Blend output exceeds its evaluation budget");
      const auto intervals = *requested_intervals;
      std::vector<DrawItem> output;
      output.reserve(intervals + 1);
      const auto color_spline = spline && !spline->paints.empty() && spline->paints.front()
          ? std::make_shared<const BlendColorSplineSegment>(*spline->paints.front())
          : std::shared_ptr<const BlendColorSplineSegment>{};
      const auto last = blend_last_valid_.find(blend.id);
      const auto fill_progress = blend.spacing_mode == BlendSpacingMode::smooth_color && continuous_surface
          ? prepare_blend_progress_ramp(blend.fill_profile,
                last != blend_last_valid_.end() && !last->second.empty()
                    ? last->second.front().continuous_blend_fill_progress : nullptr)
          : nullptr;
      DrawItem left_endpoint = *left_item;
      left_endpoint.paint_visible = true;
      if (blend.spacing_mode == BlendSpacingMode::smooth_color &&
          continuous_surface) {
        left_endpoint.continuous_blend_owner = blend.id;
        left_endpoint.blend_color_space = blend.color_space;
        left_endpoint.blend_longest_hue_route = blend.longest_hue_route;
        left_endpoint.continuous_blend_parameter = 0.0;
        left_endpoint.continuous_blend_fill_progress = fill_progress;
        left_endpoint.continuous_blend_color_spline = color_spline;
        std::string endpoint_diagnostic;
        left_endpoint.continuous_blend_path = interpolate_blend_paths(
            *left_item->path, *right_item->path, 0.0,
            left_start, right_start, blend.reverse_a, blend.reverse_b,
            &endpoint_diagnostic);
        if (!left_endpoint.continuous_blend_path)
          return fallback(endpoint_diagnostic);
      }
      DrawItem right_endpoint = *right_item;
      right_endpoint.paint_visible = true;
      if (blend.spacing_mode == BlendSpacingMode::smooth_color &&
          continuous_surface) {
        right_endpoint.continuous_blend_owner = blend.id;
        right_endpoint.blend_color_space = blend.color_space;
        right_endpoint.blend_longest_hue_route = blend.longest_hue_route;
        right_endpoint.continuous_blend_parameter = 1.0;
        right_endpoint.continuous_blend_fill_progress = fill_progress;
        right_endpoint.continuous_blend_color_spline = color_spline;
        std::string endpoint_diagnostic;
        right_endpoint.continuous_blend_path = interpolate_blend_paths(
            *left_item->path, *right_item->path, 1.0,
            left_start, right_start, blend.reverse_a, blend.reverse_b,
            &endpoint_diagnostic);
        if (!right_endpoint.continuous_blend_path)
          return fallback(endpoint_diagnostic);
      }
      const bool continuous_steps = blend.spacing_mode == BlendSpacingMode::smooth_color &&
          continuous_surface;
      const auto steps = blend_range_samples(range, range_span, intervals, continuous_steps);
      if (range_context && range_context->samples) *range_context->samples = steps;
      // A partial sweep still paints from the true sources, so its colors match
      // the same place of the complete Blend.
      const auto sweep_endpoints = ranged && continuous_steps
          ? std::make_shared<const BlendContinuousEndpoints>(
                BlendContinuousEndpoints{left_endpoint, right_endpoint})
          : std::shared_ptr<const BlendContinuousEndpoints>{};
      std::size_t sweep_run{};
      const auto finish_step = [&](DrawItem& item, const BlendRangeSample& step) {
        if (step.starts_run) ++sweep_run;
        if (center_path) {
          auto owner = std::move(item.continuous_blend_owner);
          auto path = std::move(item.continuous_blend_path);
          move_member(item, range_shift(step, range_span));
          item.continuous_blend_owner = std::move(owner);
          item.continuous_blend_path = std::move(path);
        }
        if (!item.continuous_blend_owner) return;
        item.continuous_blend_endpoints = sweep_endpoints;
        // The renderer sweeps consecutive items of one owner.
        if (sweep_run > 0)
          item.continuous_blend_owner = Uuid{blend.id.text() + "-run-" + std::to_string(sweep_run)};
      };
      BlendColorInterpolationCache colors{blend.color_space, blend.longest_hue_route};
      for (std::size_t index = 0; index < steps.size(); ++index) {
        const auto& step = steps[index];
        const double t = step.t;
        if (t <= 0.0 || t >= 1.0) {
          DrawItem endpoint = t <= 0.0 ? left_endpoint : right_endpoint;
          finish_step(endpoint, step);
          output.push_back(std::move(endpoint));
          continue;
        }
        const double shape_t = blend_profile_progress(blend.shape_profile, t);
        const double fill_t = blend_profile_progress(blend.fill_profile, t);
        const double stroke_t = blend_profile_progress(blend.stroke_profile, t);
        std::string diagnostic;
        const auto previous = blend_last_valid_.find(blend.id);
        const bool sources_or_recipe_changed = std::ranges::any_of(sources,
            [&](const Uuid& source) { return affected.contains(source); }) || std::ranges::any_of(
            changed, [&](const Uuid& id) {
              return id == blend.id || std::ranges::any_of(sources,
                  [&](const Uuid& source) {
                    return document.parent_of(source) == id ||
                        blend_source_contains(document, source, id);
                  });
            });
        auto path = !ranged && !structural && !skipped_revisions &&
                (paint_only || !sources_or_recipe_changed) &&
                previous != blend_last_valid_.end() &&
                previous->second.size() == intervals + 1
            ? previous->second[blend.reverse_stacking ? intervals - index : index].path
            : interpolate_blend_paths(
                  *left_item->path, *right_item->path, shape_t,
                  left_start, right_start, blend.reverse_a, blend.reverse_b,
                  &diagnostic);
        if (!path) return fallback(diagnostic);
        auto appearance = interpolate_blend_appearance(
            left_item->appearance_program, right_item->appearance_program,
            fill_t, &diagnostic, blend.color_space, &colors, stroke_t, blend.longest_hue_route,
            spline ? std::span<const std::optional<BlendColorSplineSegment>>{spline->paints}
                   : std::span<const std::optional<BlendColorSplineSegment>>{});
        if (!diagnostic.empty()) return fallback(diagnostic);
        DrawItem item = *left_item;
        item.owner = blend.id;
        item.source = blend.id;
        item.path = std::move(path);
        item.world_matrix = compose(blend_matrix, spline && spline->shape
            ? blend_shape_spline_transform(*spline->shape, left_relative, right_relative, shape_t)
            : interpolated_transform(shape_t));
        item.transform = decompose(item.world_matrix).value_or(TransformIntent{});
        item.local_bounds = item.path->bounds;
        item.transformed_bounds = transformed_bounds(
            item.local_bounds, item.world_matrix);
        item.appearance_program = std::move(appearance);
        item.style_program.clear();
        item.appearance_layers.clear();
        item.text_layout.reset();
        item.text_paint_plan.reset();
        item.local_clip.reset();
        item.local_clip_path.reset();
        item.generated_instance = true;
        item.instance_index = static_cast<std::uint32_t>(output.empty() ? 0 : output.size() - 1);
        if (blend.spacing_mode == BlendSpacingMode::smooth_color &&
            continuous_surface) {
          item.continuous_blend_owner = blend.id;
          item.blend_color_space = blend.color_space;
          item.blend_longest_hue_route = blend.longest_hue_route;
          item.continuous_blend_parameter = t;
          item.continuous_blend_fill_progress = fill_progress;
          item.continuous_blend_color_spline = color_spline;
          item.continuous_blend_path = item.path;
        }
        for (auto& entry : item.appearance_program) {
          entry.mapping_bounds = item.local_bounds;
          entry.mapping_world = item.world_matrix;
        }
        item.color = colors.sample(left_item->color, right_item->color, fill_t,
            spline && spline->item_color ? &*spline->item_color : nullptr);
        item.paint_visible = true;
        update_appearance_visual_bounds(item);
        finish_step(item, step);
        output.push_back(std::move(item));
        ++update.scene_items_rebuilt;
      }
      if (!apply_spine(output, steps))
        return fallback("Blend replacement spine is missing or unsampleable");
      std::string effector_diagnostic;
      auto effected = apply_effectors(std::move(output), effector_diagnostic);
      if (!effected) return fallback(effector_diagnostic);
      output = std::move(*effected);
      apply_generator_appearance(output);
      if (blend.reverse_stacking) std::ranges::reverse(output);
      sort_generated_members(output, blend.draw_order, blend.draw_order_seed, true);
      blend_last_valid_[blend.id] = output;
      while (blend_last_valid_.size() > 1024) blend_last_valid_.erase(blend_last_valid_.begin());
      return output;
    };
