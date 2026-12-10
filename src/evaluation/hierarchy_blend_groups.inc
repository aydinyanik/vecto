      // A group is one logical Blend sample, with independently painted leaves.
      // Reuse ordinary path blending for each leaf pair, then place/effect the
      // complete sample so nesting does not change spacing or Effector identity.
      if (std::ranges::any_of(source_members,
          [](const auto& members) { return members.size() > 1; })) {
        const auto owner_inverse = inverse(blend_matrix);
        if (!owner_inverse) return fallback("Blend transform cannot be inverted");
        const auto* appearance = document.appearance.appearance_of(blend.id);
        bool continuous_members = sources.size() == 2 &&
            blend.spacing_mode == BlendSpacingMode::smooth_color &&
            source_members[0].size() == source_members[1].size() &&
            !blend.spine && blend.effectors.empty() &&
            (!appearance || (appearance->base_entries.empty() && appearance->style_tags.empty()));
        std::size_t continuous_intervals = 1;
        if (continuous_members) {
          for (std::size_t member = 0; member < source_members[0].size(); ++member) {
            const auto& left = *source_members[0][member];
            const auto& right = *source_members[1][member];
            if (!continuous_sources(left, right) || left.composite_scopes != right.composite_scopes ||
                left.local_clip || right.local_clip || left.local_clip_path || right.local_clip_path) {
              continuous_members = false;
              break;
            }
            const double extent = blend_edge_displacement(left.transformed_bounds, right.transformed_bounds);
            const double paint = blend_appearance_difference(left.appearance_program, right.appearance_program);
            const auto count = blend_interval_count(std::ceil(paint / 0.08) + std::ceil(extent / 64.0));
            continuous_intervals = count ? std::max(continuous_intervals, *count) : 1000;
          }
        }
        if (continuous_members) {
          // Keep one contiguous adaptive sweep per corresponding clone. Forcing
          // specified steps here expands a small Cloner into thousands of fully
          // painted copies and prevents the renderer from using its retained mesh.
          if (continuous_intervals > 999 || source_members[0].size() > 100000 / (continuous_intervals + 1))
            return fallback("Blend output exceeds its evaluation budget");
          std::vector<DrawItem> output;
          output.reserve(source_members[0].size() * (continuous_intervals + 1));
          for (std::size_t member = 0; member < source_members[0].size(); ++member) {
            const auto& original_from = *source_members[0][member];
            const auto& original_to = *source_members[1][member];
            DrawItem from = original_from, to = original_to;
            from.owner = from.source = sources[0];
            to.owner = to.source = sources[1];
            BlendIntent pair = blend;
            pair.id = Uuid{pair.id.text() + "-smooth-member-" + std::to_string(member)};
            pair.children = {sources[0], sources[1]};
            pair.source_a = sources[0]; pair.source_b = sources[1];
            pair.start_anchor_a.reset(); pair.start_anchor_b.reset(); pair.segment_pairs.clear();
            const auto correspondence = infer_blend_correspondence(*from.path, *to.path);
            if (!correspondence) return fallback("Blend member correspondence is unavailable");
            pair.start_index_a = static_cast<std::uint32_t>(correspondence->source_a_start);
            pair.start_index_b = static_cast<std::uint32_t>(correspondence->source_b_start);
            pair.reverse_a = correspondence->source_a_reversed ^ blend.reverse_a;
            pair.reverse_b = correspondence->source_b_reversed ^ blend.reverse_b;
            const BlendRangeContext member_context{{}, center_path, nullptr};
            auto generated = apply_blend(pair, blend_matrix, {std::move(from), std::move(to)}, {},
                                         continuous_intervals, nullptr, &member_context);
            if ((!ranged && generated.size() != continuous_intervals + 1) ||
                std::ranges::any_of(generated, [&](const DrawItem& item) {
                  return item.stale || (ranged ? !item.continuous_blend_owner
                                               : item.continuous_blend_owner != pair.id);
                })) return fallback("Blend members could not be evaluated as continuous surfaces");
            for (std::size_t index = 0; index < generated.size(); ++index) {
              auto& item = generated[index];
              const auto sample = blend.reverse_stacking ? generated.size() - 1 - index : index;
              const auto* endpoint = item.continuous_blend_parameter <= 0.0 ? &original_from :
                  item.continuous_blend_parameter >= 1.0 ? &original_to : nullptr;
              item.owner = endpoint ? endpoint->owner : blend.id;
              item.source = endpoint ? endpoint->source : blend.id;
              item.member_index = item.instance_index = static_cast<std::uint32_t>(sample);
              item.member_count = static_cast<std::uint32_t>(generated.size());
            }
            output.insert(output.end(), std::make_move_iterator(generated.begin()),
                          std::make_move_iterator(generated.end()));
          }
          blend_last_valid_[blend.id] = output;
          while (blend_last_valid_.size() > 1024) blend_last_valid_.erase(blend_last_valid_.begin());
          return output;
        }
        const auto bounds_of = [&](const auto& members) {
          std::optional<Rect> bounds;
          for (const auto* member : members) {
            const auto local = transformed_bounds(member->local_bounds,
                compose(*owner_inverse, member->world_matrix));
            bounds = bounds ? united(*bounds, local) : local;
          }
          return bounds.value_or(Rect{});
        };
        std::vector<std::vector<DrawItem>> samples;
        std::vector<DrawItem> frames;
        std::size_t item_count{};
        const auto length = spine_length();
        for (std::size_t pair_index = 0; pair_index + 1 < sources.size(); ++pair_index) {
          const auto& left = source_members[pair_index];
          const auto& right = source_members[pair_index + 1];
          const Rect a = bounds_of(left), b = bounds_of(right);
          const double extent = blend_range_extent_scale(range) *
              (length ? *length / double(sources.size() - 1) :
                  std::max(std::hypot(a.x - b.x, a.y - b.y),
                      std::hypot(a.x + a.width - b.x - b.width,
                                 a.y + a.height - b.y - b.height)));
          std::optional<std::size_t> requested_intervals{std::size_t(blend.intermediate_count) + 1};
          if (blend.spacing_mode == BlendSpacingMode::specified_distance)
            requested_intervals = blend_interval_count(std::ceil(extent / blend.distance));
          else if (blend.spacing_mode == BlendSpacingMode::smooth_color) {
            double paint{};
            for (std::size_t index = 0; index < std::min(left.size(), right.size()); ++index)
              paint = std::max(paint, blend_appearance_difference(
                  left[index]->appearance_program, right[index]->appearance_program));
            requested_intervals = blend_interval_count(std::ceil(paint * 255.0) + std::ceil(extent / 2.0));
          }
          if (!requested_intervals) return fallback("Blend output exceeds its evaluation budget");
          const auto intervals = *requested_intervals;
          const auto member_count = std::max(left.size(), right.size());
          if (intervals > 999 || samples.size() + intervals + (samples.empty() ? 1 : 0) > 1000 ||
              member_count > 100000 / (intervals + 1) ||
              item_count + member_count * (intervals + 1) > 100000)
            return fallback("Blend output exceeds its evaluation budget");
          std::vector<std::vector<DrawItem>> pair_samples(intervals + 1);
          const auto collapsed = [&](const DrawItem& counterpart, Rect target) {
            DrawItem item = counterpart;
            // Degenerate evaluated geometry only; source intent is untouched.
            item.world_matrix = compose(blend_matrix,
                {0.0, 0.0, 0.0, 0.0, target.x + target.width * 0.5,
                 target.y + target.height * 0.5});
            item.transformed_bounds = transformed_bounds(item.local_bounds, item.world_matrix);
            return item;
          };
          for (std::size_t member = 0; member < member_count; ++member) {
            DrawItem from = member < left.size() ? *left[member] : collapsed(*right[member], a);
            DrawItem to = member < right.size() ? *right[member] : collapsed(*left[member], b);
            const auto original_from = from, original_to = to;
            from.owner = from.source = sources[pair_index];
            to.owner = to.source = sources[pair_index + 1];
            from.continuous_blend_owner.reset(); to.continuous_blend_owner.reset();
            from.continuous_blend_path.reset(); to.continuous_blend_path.reset();
            BlendIntent pair = blend;
            pair.id = Uuid{pair.id.text() + "-member-" + std::to_string(pair_index) + "-" + std::to_string(member)};
            pair.children = {from.owner, to.owner};
            pair.source_a = from.owner; pair.source_b = to.owner;
            pair.start_anchor_a.reset(); pair.start_anchor_b.reset(); pair.segment_pairs.clear();
            pair.spine.reset(); pair.effectors.clear(); pair.reverse_stacking = false;
            pair.range_start = 0.0; pair.range_end = 1.0; pair.range_offset = 0.0;
            pair.spacing_mode = BlendSpacingMode::specified_steps;
            pair.intermediate_count = static_cast<std::uint32_t>(intervals - 1);
            const auto correspondence = infer_blend_correspondence(*from.path, *to.path);
            if (!correspondence) return fallback("Blend member correspondence is unavailable");
            pair.start_index_a = static_cast<std::uint32_t>(correspondence->source_a_start);
            pair.start_index_b = static_cast<std::uint32_t>(correspondence->source_b_start);
            pair.reverse_a = correspondence->source_a_reversed ^ blend.reverse_a;
            pair.reverse_b = correspondence->source_b_reversed ^ blend.reverse_b;
            auto generated = apply_blend(pair, blend_matrix, {std::move(from), std::move(to)}, {}, {}, nullptr, nullptr);
            if (generated.size() != intervals + 1 ||
                std::ranges::any_of(generated, [](const DrawItem& item) { return item.stale; }))
              return fallback("Blend members could not be evaluated");
            for (std::size_t index = 0; index <= intervals; ++index) {
              if ((index == 0 && member >= left.size()) ||
                  (index == intervals && member >= right.size())) continue;
              auto item = std::move(generated[index]);
              if (index == 0) item = original_from;
              else if (index == intervals) item = original_to;
              else item.owner = item.source = blend.id;
              pair_samples[index].push_back(std::move(item));
            }
          }
          const double pair_count = double(sources.size() - 1);
          const BlendRangeSpan pair_span{pair_index / pair_count, (pair_index + 1.0) / pair_count};
          const auto steps = blend_range_samples(range, pair_span, intervals, false);
          const auto step_index = [&](const BlendRangeSample& step) {
            return static_cast<std::size_t>(std::llround(step.t * double(intervals)));
          };
          std::vector<DrawItem> pair_frames;
          for (const auto& step : steps) {
            const auto& sample = pair_samples[step_index(step)];
            std::vector<const DrawItem*> members;
            for (const auto& item : sample) members.push_back(&item);
            const auto bounds = bounds_of(members);
            DrawItem frame;
            frame.world_matrix = compose(blend_matrix,
                {1.0, 0.0, 0.0, 1.0, bounds.x + bounds.width * 0.5,
                 bounds.y + bounds.height * 0.5});
            frame.local_bounds = {-bounds.width * 0.5, -bounds.height * 0.5,
                                   bounds.width, bounds.height};
            pair_frames.push_back(std::move(frame));
          }
          const auto unplaced_frames = pair_frames;
          if (!apply_spine(pair_frames, steps))
            return fallback("Blend replacement spine is missing or unsampleable");
          if (center_path)
            for (std::size_t frame_index = 0; frame_index < pair_frames.size(); ++frame_index)
              move_member(pair_frames[frame_index], range_shift(steps[frame_index], pair_span));
          for (std::size_t placed = 0; placed < steps.size(); ++placed) {
            const auto index = step_index(steps[placed]);
            // Adjacent pairs share a source, already emitted by the earlier pair.
            if (pair_index > 0 && index == 0 && !samples.empty()) continue;
            const auto delta = compose(pair_frames[placed].world_matrix,
                                       *inverse(unplaced_frames[placed].world_matrix));
            for (auto& item : pair_samples[index]) {
              move_member(item, delta);
              item.member_index = item.instance_index = static_cast<std::uint32_t>(samples.size());
              for (auto& scope : item.composite_scopes)
                if (std::ranges::any_of(sources, [&](const Uuid& source) {
                      return blend_source_contains(document, source, scope.object);
                    })) scope.object = Uuid{scope.object.text() + "-blend-" + std::to_string(samples.size())};
            }
            item_count += pair_samples[index].size();
            samples.push_back(std::move(pair_samples[index]));
            frames.push_back(std::move(pair_frames[placed]));
          }
        }
        for (auto& sample : samples)
          for (auto& item : sample) item.member_count = static_cast<std::uint32_t>(samples.size());
        std::vector<DrawItem> output;
        if (blend.effectors.empty()) {
          for (auto& sample : samples)
            output.insert(output.end(), std::make_move_iterator(sample.begin()),
                          std::make_move_iterator(sample.end()));
        } else {
          std::string diagnostic;
          auto effected = apply_effectors(std::move(frames), diagnostic, &samples);
          if (!effected) return fallback(diagnostic);
          output = std::move(*effected);
        }
        apply_generator_appearance(output);
        // Reverse complete copies after Effectors, preserving both stable member
        // identities and the painting order inside each group.
        if (blend.reverse_stacking)
          std::stable_sort(output.begin(), output.end(), [](const DrawItem& a, const DrawItem& b) {
            return a.member_index > b.member_index;
          });
        sort_generated_members(output, blend.draw_order, blend.draw_order_seed);
        blend_last_valid_[blend.id] = output;
        while (blend_last_valid_.size() > 1024) blend_last_valid_.erase(blend_last_valid_.begin());
        return output;
      }
