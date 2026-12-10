  for (const auto &bend : document.bends_) {
    write_common("deformer", bend);
    // The settings are fields of the deformer record; every kind stores its frame size.
    stream << ",\n        \"" << kDeformerKind << "\": \"" << deformer_kind_name(bend.kind) << '"'
           << ",\n        \"" << kBendWidth << "\": " << decimal(bend.width)
           << ",\n        \"" << kBendHeight << "\": " << decimal(bend.height)
           << ",\n        \"" << kWarpColumns << "\": " << bend.grid_columns
           << ",\n        \"" << kWarpRows << "\": " << bend.grid_rows;
    write_children(bend.children);
    stream << "],\n      \"field_assignments\": ";
    write_field_assignments(stream, document, bend.id, bend.field_assignments);
    // A knot's fields come from its Grid Warp knot record where the deformer is a
    // Grid Warp, else from the knot.
    stream << ",\n      \"grid_knots\": [";
    for (std::size_t index = 0; index < bend.grid_knots.size(); ++index) {
      const auto &knot = bend.grid_knots[index];
      stream << (index ? "," : "") << "{\"id\":\"" << escaped(knot.id.text()) << '"';
      const auto field = [&](std::string_view key, AnimationValue stored) {
        const auto* record = find_authored_record_field(AuthoredRecord::grid_knot, key);
        const auto value = bound_value({record->property, {knot.id}}, document, bend.id);
        stream << ",\"" << key << "\": ";
        write_animation_value(stream, record->property->type, value ? *value : stored);
      };
      field("position.x", knot.position.x);
      field("position.y", knot.position.y);
      field("handle_u.x", knot.handle_u.x);
      field("handle_u.y", knot.handle_u.y);
      field("handle_v.x", knot.handle_v.x);
      field("handle_v.y", knot.handle_v.y);
      field("linked", knot.linked);
      stream << '}';
    }
    stream << "],\n      \"noise\": ";
    write_owned_noise(stream, document, AuthoredRecord::node_noise, bend.id, bend.noise, "noise.remap.point.*.");
    stream << ",\n      \"radial_scale_profile\": ";
    write_profile(stream, document, bend.id, "profile.pinch-scale.point.*.", {}, bend.radial_scale_profile);
    stream << ",\n      \"radial_rotation_profile\": ";
    write_profile(stream, document, bend.id, "profile.pinch-rotation.point.*.", {}, bend.radial_rotation_profile);
    stream << ",\n      \"spline_scale_profile\": ";
    write_profile(stream, document, bend.id, "profile.spline-scale.point.*.", {}, bend.spline_scale_profile);
    stream << ",\n      \"spline_rotation_profile\": ";
    write_profile(stream, document, bend.id, "profile.spline-rotation.point.*.", {}, bend.spline_rotation_profile);
    if (bend.kind == DeformerKind::spirograph) {
      stream << ",\n      \"spirograph_radius_profile\": ";
      write_profile(stream, document, bend.id, "profile.spirograph-radius.point.*.", {}, bend.spirograph.radius_profile);
    }
    if (bend.kind == DeformerKind::rig_binding) {
      // Structural bind record: each route Bone's frame in the binding's space, with
      // its Rig Binding Bone record's influence.
      stream << ",\n      \"rig_route\": [";
      for (std::size_t index = 0; index < bend.rig_binding.route.size(); ++index) {
        const auto& bone = bend.rig_binding.route[index];
        stream << (index ? "," : "") << "{\"bone\":\"" << escaped(bone.bone.text()) << "\",\"x\":"
               << decimal(bone.origin.x) << ",\"y\":" << decimal(bone.origin.y) << ",\"angle\":"
               << decimal(bone.angle) << ",\"length\":" << decimal(bone.length);
        // The Bone's width and side at bind, only when it was scaled or mirrored.
        if (bone.across.x != 0 || bone.across.y != 0)
          stream << ",\"across_x\":" << decimal(bone.across.x) << ",\"across_y\":" << decimal(bone.across.y);
        bool first = false;
        write_authored_record(stream, document, AuthoredRecord::rig_bone, bend.id, {bone.bone}, ",", first);
        stream << '}';
      }
      stream << ']';
      stream << ",\n      \"rig_method\": \"" << rig_binding_method_name(bend.rig_binding.method) << '"';
      // Rest-space weights: per part, one Paint Field grid per route Bone, then
      // the painted Delta Mush mask and the captured coverage when present.
      if (const auto& weights = bend.rig_binding.weights) {
        stream << ",\n      \"rig_weights\": [";
        for (std::size_t part = 0; part < weights->parts.size(); ++part) {
          const auto& value = weights->parts[part];
          stream << (part ? "," : "") << "\n        {\"part\":\"" << escaped(value.part.text()) << "\",\"bones\":[";
          for (std::size_t bone = 0; bone < value.bones.size(); ++bone) {
            stream << (bone ? "," : "");
            write_paint_field_tiles(stream, value.bones[bone], "          ");
          }
          stream << ']';
          for (const auto& [key, grid] : {std::pair{"mush", &value.mush}, std::pair{"coverage", &value.coverage}})
            if (!grid->empty()) {
              stream << ",\"" << key << "\":";
              write_paint_field_tiles(stream, *grid, "          ");
            }
          stream << '}';
        }
        stream << ']';
      }
      // Mesh: each part's captured rest coverage, which the mesh is built from.
      if (const auto& cage = bend.rig_binding.cage) {
        stream << ",\n      \"rig_cage\": [";
        for (std::size_t part = 0; part < cage->parts.size(); ++part) {
          const auto& value = cage->parts[part];
          stream << (part ? "," : "") << "\n        {\"part\":\"" << escaped(value.part.text()) << "\",\"coverage\":";
          write_paint_field_tiles(stream, value.coverage, "          ");
          stream << '}';
        }
        stream << ']';
      }
    }
    stream << "\n    }";
    emitted_node = true;
  }
