      else if (candidate.raster.find_image(id) || candidate.raster.find_paint_layer(id)) {
        const auto update_raster = [&](auto raster) {
          if (transform_property(edit.id)) {
            const auto* value = std::get_if<double>(&edit.value);
            if (!value || !is_finite(*value)) return false;
            double* target = edit.id == kTransformPositionX ? &raster.transform.position.x :
                edit.id == kTransformPositionY ? &raster.transform.position.y :
                edit.id == kTransformRotation ? &raster.transform.rotation :
                edit.id == kTransformScaleX ? &raster.transform.scale.x :
                edit.id == kTransformScaleY ? &raster.transform.scale.y :
                edit.id == kTransformOriginX ? &raster.transform.origin.x : &raster.transform.origin.y;
            *target = edited_number(*target, *value, edit.mode); raster.transform.affine.reset();
          } else if (edit.id == kNodeVisibility && std::holds_alternative<Visibility>(edit.value)) {
            raster.visibility = std::get<Visibility>(edit.value);
          } else if (edit.id == kNodeEnabled && std::holds_alternative<bool>(edit.value)) {
            raster.enabled = std::get<bool>(edit.value);
          } else if (edit.id == kImageFit) {
            if constexpr (std::is_same_v<decltype(raster), ImageIntent>) {
              const auto* value = std::get_if<std::string>(&edit.value);
              const auto fit = value ? parse_image_fit(*value) : std::nullopt;
              if (!fit || !image_source_target(raster)) return false;
              raster.fit = *fit;
            } else return false;
          } else return false;
          return replace_intent(candidate, id, std::move(raster));
        };
        const auto* image = candidate.raster.find_image(id);
        if (!(image ? update_raster(*image) : update_raster(*candidate.raster.find_paint_layer(id))))
          return failure("Raster property edit requires a valid value and must commit atomically");
      }
