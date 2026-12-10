        for (auto& composite : item.composite_scopes) if (composite.shape_clip) {
          auto clip = std::make_shared<EvaluatedShapeClip>();
          std::optional<Rect> bounds;
          for (const auto& part : composite.shape_clip->paths) {
            auto path = deform_auxiliary(part.path,
                compose(*bend_inverse, compose(composite.clip_to_world, part.to_clip)));
            if (!path) continue;
            bounds = bounds ? united(*bounds, path->bounds) : path->bounds;
            clip->paths.push_back({std::move(path), {}});
          }
          clip->bounds = bounds.value_or(Rect{});
          composite.shape_clip = std::move(clip);
          composite.clip_to_world = bend_matrix;
        }
