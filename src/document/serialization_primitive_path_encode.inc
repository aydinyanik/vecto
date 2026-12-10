  for (const auto &primitive : document.primitives_) {
    write_common("primitive", primitive);
    stream << ",\n        \"primitive.kind\": \""
           << primitive_kind_name(primitive.kind) << '"';
    if (primitive.kind == PrimitiveKind::parametric_3d)
      stream << ",\n        \"primitive3d.kind\": \""
             << parametric_3d_type(primitive.parametric_3d.kind)->id << '"';
    if (primitive.kind == PrimitiveKind::material &&
        primitive.material_output_size != kMaterialDefaultOutputSize)
      stream << ",\n        \"material.output_size\": " << primitive.material_output_size;
    if (primitive.kind == PrimitiveKind::material &&
        primitive.material_preview_size != kMaterialDefaultPreviewSize)
      stream << ",\n        \"material.preview_size\": " << primitive.material_preview_size;
    write_children(primitive.children);
    stream << "]";
    write_shape_fields(primitive);
    if (primitive.kind == PrimitiveKind::barcode) {
      stream << ",\n      \"barcode_segments\": \""
             << escaped(barcode_segments_json(primitive.barcode.read())) << '"';
    }
    stream << "\n    }";
    emitted_node = true;
  }
  // A Path, or a 3D Spline: the same record under its own type. The spline's
  // point records also carry local Z (path.point.*.position.z and both handles).
  const auto write_curve = [&](const char* type, const PathIntent& path) {
    write_common(type, path);
    stream << ",\n        \"path.even_odd\": "
           << (path.even_odd ? "true" : "false");
    write_children(path.children);
    stream << "]"
           << ",\n      \"contours\": [";
    // Anchor positions, handles and corner radii are fields of the path point
    // record; its index is the anchor's position in contour order.
    std::uint32_t anchor_position = 0;
    for (std::size_t contour_index = 0; contour_index < path.contours.size();
         ++contour_index) {
      const auto &contour = path.contours[contour_index];
      if (contour_index)
        stream << ',';
      stream << "{\"id\":\"" << escaped(contour.id.text())
             << "\",\"closed\":" << (contour.closed ? "true" : "false")
             << ",\"anchors\":[";
      for (std::size_t anchor_index = 0; anchor_index < contour.anchors.size();
           ++anchor_index) {
        const auto &anchor = contour.anchors[anchor_index];
        if (anchor_index)
          stream << ',';
        stream << "{\"id\":\"" << escaped(anchor.id.text())
               << "\",\"point_id\":" << anchor.point_id.value()
               << ",\"point_type\":\"" << path_point_type_name(anchor.type) << '"';
        bool first = false;
        write_authored_record(stream, document, AuthoredRecord::path_point, path.id, {anchor.id}, ",", first,
                              anchor_position++);
        stream << ",\"binding\":";
        if (anchor.binding)
          stream << "{\"controller\":\"" << escaped(anchor.binding->controller.text())
                 << "\",\"bind_position\":[" << decimal(anchor.binding->bind_position.x)
                 << ',' << decimal(anchor.binding->bind_position.y) << "]}";
        else stream << "null";
        stream << '}';
      }
      stream << "],\"segments\":[";
      for (std::size_t segment = 0; segment < contour.segments.size();
           ++segment) {
        if (segment)
          stream << ',';
        stream << '"' << escaped(contour.segments[segment].text()) << '"';
      }
      stream << "]}";
    }
    stream << "],\n      \"pressure_profile\": [";
    for (std::size_t knot = 0; knot < path.pressure_profile.size(); ++knot) {
      if (knot) stream << ',';
      stream << "{\"position\":" << decimal(path.pressure_profile[knot].position)
             << ",\"pressure\":" << decimal(path.pressure_profile[knot].pressure)
             << ",\"tilt_x\":" << decimal(path.pressure_profile[knot].tilt_x)
             << ",\"tilt_y\":" << decimal(path.pressure_profile[knot].tilt_y)
             << ",\"velocity\":" << decimal(path.pressure_profile[knot].velocity);
      if (path.pressure_profile[knot].roll != 0)
        stream << ",\"roll\":" << decimal(path.pressure_profile[knot].roll);
      stream << '}';
    }
    stream << ']';
    stream << ",\n      \"point_selection_tags\": [";
    for (std::size_t i = 0; i < path.point_selection_tags.size(); ++i) {
      const auto& tag = path.point_selection_tags[i];
      if (i) stream << ',';
      stream << "{\"id\":\"" << escaped(tag.id.text()) << "\",\"name\":\""
             << escaped(tag.name) << "\",\"members\":[";
      for (std::size_t j = 0; j < tag.members.size(); ++j) {
        if (j) stream << ',';
        stream << '"' << escaped(tag.members[j].text()) << '"';
      }
      stream << "]}";
    }
    stream << ']';
    stream << "\n    }";
    emitted_node = true;
  };
  for (const auto& path : document.paths_) write_curve("path", path);
  for (const auto& spline : document.splines_3d_) write_curve("spline_3d", spline);
