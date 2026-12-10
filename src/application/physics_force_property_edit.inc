      else if(const auto* source=candidate.physics.find_physics_force(id)) {
        auto f=*source;
        if(transform_property(edit.id)) {
          const auto* v=std::get_if<double>(&edit.value);if(!v||!is_finite(*v))return failure("Force placement requires a finite number");
          double* n=edit.id==kTransformPositionX?&f.transform.position.x:edit.id==kTransformPositionY?&f.transform.position.y:
            edit.id==kTransformRotation?&f.transform.rotation:edit.id==kTransformScaleX?&f.transform.scale.x:
            edit.id==kTransformScaleY?&f.transform.scale.y:edit.id==kTransformOriginX?&f.transform.origin.x:&f.transform.origin.y;
          *n=edited_number(*n,*v,edit.mode);f.transform.affine.reset();
        } else if(edit.id==kNodeEnabled) {
          const auto* v=std::get_if<bool>(&edit.value);if(!v)return failure("Force enabled requires a Boolean");f.enabled=*v;
        } else if(edit.id==kNodeVisibility) {
          const auto* v=std::get_if<Visibility>(&edit.value);if(!v)return failure("Force visibility requires a tri-state value");f.visibility=*v;
        } else return failure("Unsupported force property");
        if(!candidate.physics.replace_physics_force(std::move(f)))return failure("Force placement edit failed atomically");
      }
