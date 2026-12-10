      else if (candidate.point_source(id)) {
        if (candidate.effective_lock(id,LockScope::transform)) return failure("Point source is locked");
        const auto update = [&](auto& source) -> bool {
          if (transform_property(edit.id)) {
            const auto* number = std::get_if<double>(&edit.value);
            if (!number || !is_finite(*number)) return false;
            double* target = edit.id == kTransformPositionX ? &source.transform.position.x :
                edit.id == kTransformPositionY ? &source.transform.position.y :
                edit.id == kTransformRotation ? &source.transform.rotation :
                edit.id == kTransformScaleX ? &source.transform.scale.x :
                edit.id == kTransformScaleY ? &source.transform.scale.y :
                edit.id == kTransformOriginX ? &source.transform.origin.x : &source.transform.origin.y;
            *target = edited_number(*target, *number, edit.mode); source.transform.affine.reset();
            return is_finite(*target);
          }
          if (edit.id == kNodeVisibility) {
            if (const auto* v = std::get_if<Visibility>(&edit.value)) {source.visibility=*v;return true;}
          } else if (edit.id == kNodeEnabled) {
            if (const auto* v = std::get_if<bool>(&edit.value)) {source.enabled=*v;return true;}
          }
          if constexpr (std::is_same_v<std::decay_t<decltype(source)>,PointGeneratorIntent>) {
            if(edit.id.starts_with("cloner."))return apply_cloner_property_edit(source,edit).ok;
          }
            if(edit.id=="point_generator.display_size" || edit.id=="point_cloud.display_size") {
              const auto* v=std::get_if<double>(&edit.value);if(!v)return false;
              source.display_size=edited_number(source.display_size,*v,edit.mode);return true;
            }
            if(edit.id=="point_generator.show_orientation" || edit.id=="point_cloud.show_orientation") {
              const auto* v=std::get_if<bool>(&edit.value);if(!v)return false;
              source.show_orientation=*v;return true;
            }
            if(edit.id=="point_generator.display_color" || edit.id=="point_cloud.display_color") {
              const auto* v=std::get_if<Color>(&edit.value);if(!v)return false;
              source.display_color=*v;return true;
            }
          return false;
        };
        if(const auto* generator=candidate.find_point_generator(id)) {
          auto copy=*generator;
          if(!update(copy)||!candidate.replace_point_generator(id,std::move(copy)))return failure("Point Generator property is invalid");
        } else {
          auto copy=*candidate.find_point_cloud(id);
          if(!update(copy)||!candidate.replace_point_cloud(id,std::move(copy)))return failure("Point Cloud property is invalid");
        }
      }
