      } else if (type == "primitive") {
        PrimitiveIntent value;
        if (!read_common(node, value) || !read_children(node, value.children) ||
            !read_shape_fields(node, value)) return invalid(error);
        const auto *properties = node.member("properties");
        std::string kind_name;
        if (!read_string(*properties, "primitive.kind", kind_name, error))
          return invalid(error);
        const auto kind = parse_primitive_kind(kind_name);
        if (!kind)
          return invalid("primitive kind is invalid");
        value.kind = *kind;
        if (value.kind == PrimitiveKind::parametric_3d) {
          std::string shape;
          if (!read_string(*properties, "primitive3d.kind", shape, error)) return invalid(error);
          const auto shape_kind = parse_parametric_3d_kind(shape);
          if (!shape_kind) return invalid("3D primitive kind is invalid");
          value.parametric_3d = default_parametric_3d(*shape_kind);
        }
        if (value.kind == PrimitiveKind::material && properties->member("material.output_size")) {
          // MAT-013: written only when it differs from the default.
          double size{};
          if (!read_number(*properties, "material.output_size", size, error)) return invalid(error);
          if (size != std::floor(size) || size < 0.0 || size > 1.0e6 ||
              !valid_material_output_size(static_cast<std::uint32_t>(size)))
            return invalid("Material Output Size is invalid");
          value.material_output_size = static_cast<std::uint32_t>(size);
        }
        if (value.kind == PrimitiveKind::material && properties->member("material.preview_size")) {
          // MAT-013: written only when it differs from the default; 0 is the full Output Size.
          double size{};
          if (!read_number(*properties, "material.preview_size", size, error)) return invalid(error);
          if (size != std::floor(size) || size < 0.0 || size > 1.0e6 ||
              !valid_material_preview_size(static_cast<std::uint32_t>(size)))
            return invalid("Material Preview Size is invalid");
          value.material_preview_size = static_cast<std::uint32_t>(size);
        }
        if (value.kind == PrimitiveKind::barcode) {
          const auto* segments = node.member("barcode_segments");
          if (segments) {
            auto intent = value.barcode.read();
            if (segments->kind != Json::Kind::string ||
                !set_barcode_segments(intent, segments->string, error)) {
              return invalid("Invalid Barcode segments: " + error);
            }
            value.barcode.assign(std::move(intent));
          }
        }
        decoded.append(decoded.primitives_, std::move(value));
