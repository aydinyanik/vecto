      } else if (type == "text") {
        TextIntent value;
        if (!read_common(node, value) || !read_children(node, value.children) ||
            !read_string(node, "content", value.content, error))
          return invalid(error);
        // Font, size, spacing, alignment, the unranged typography, the area frame
        // and the path binding's channels are fields of the text record.
        const auto *properties = node.member("properties");
        const auto *mode = properties->member(kTextLayoutMode);
        if (!mode || mode->kind != Json::Kind::string)
          return invalid("text layout mode must be a string");
        const auto parsed = parse_text_layout_mode(mode->string);
        if (!parsed)
          return invalid("text layout mode is invalid");
        value.layout_mode = *parsed;
#include "serialization_font_links_decode.inc"
        const auto* binding = node.member("path_binding");
        if (!binding)
          return invalid("text path_binding is absent");
        if (binding->kind == Json::Kind::object) {
          ArtisticTextPathIntent path_binding;
          double contour{};
          if (!read_string(*binding, "path", path_binding.path, error) ||
              !is_uuid_v7(path_binding.path.text()) ||
              !read_number(*binding, "contour", contour, error) ||
              !serialized_size_offset(contour))
            return invalid(error.empty() ? "text path_binding is invalid"
                                         : error);
          path_binding.contour = static_cast<std::size_t>(contour);
          value.path_binding = std::move(path_binding);
        } else if (binding->kind != Json::Kind::null) {
          return invalid("text path_binding must be an object or null");
        }
#include "serialization_text_decode_helpers.inc"
        const auto *spans = node.member("spans");
        if (!expect_kind(spans, Json::Kind::array, "spans", error))
          return invalid(error);
        for (const auto &span_json : spans->array) {
          if (span_json.kind != Json::Kind::object)
            return invalid("text span must be an object");
          double start{}, end{};
          if (!read_number(span_json, "start", start, error) ||
              !read_number(span_json, "end", end, error) ||
              !serialized_size_offset(start) || !serialized_size_offset(end))
            return invalid("span range invalid");
          TextSpan span{static_cast<std::size_t>(start),
                        static_cast<std::size_t>(end),
                        {}};
          if (const auto *local_font = span_json.member("font")) {
            TextFontOverride request;
            if (!expect_kind(local_font, Json::Kind::object, "span font", error)) return invalid(error);
            if (local_font->member("family") && !read_string(*local_font, "family", request.family.emplace(), error)) return invalid(error);
            if (local_font->member("style") && !read_string(*local_font, "style", request.style.emplace(), error)) return invalid(error);
            if (local_font->member("weight") && !read_number(*local_font, "weight", request.weight.emplace(), error)) return invalid(error);
            if (local_font->member("stretch")) {
              double width{};
              if (!read_number(*local_font, "stretch", width, error) || !portable_font_axis(width)) return invalid("span font width invalid");
              request.stretch = static_cast<std::uint16_t>(width);
            }
            span.style.font = request;
          }
          if (!read_text_values(span_json, span.style.typography)) return invalid("invalid span typography");
          if (span_json.member("size") &&
              !read_number(span_json, "size", span.style.size.emplace(), error))
            return invalid(error);
          if (const auto *color_json = span_json.member("color")) {
            if (color_json->kind != Json::Kind::string)
              return invalid("span color invalid");
            span.style.color = decoded_color(color_json->string);
            if (!span.style.color)
              return invalid("span color invalid");
          }
          if (const auto *transform = span_json.member("glyph_transform")) {
            if (transform->kind != Json::Kind::array ||
                transform->array.size() != 6)
              return invalid("glyph_transform invalid");
            std::array<double, 6> affine{};
            for (std::size_t index = 0; index < 6; ++index) {
              if (transform->array[index].kind != Json::Kind::number)
                return invalid("glyph_transform invalid");
              affine[index] = transform->array[index].number;
            }
            span.style.glyph_transform = affine;
          }
          value.spans.push_back(std::move(span));
        }
        if (!read_effector_assignments(node.member("effector_assignments"),
                                       value.effectors, value.id))
          return invalid(error);
        // Text Field layers (data-sources.md 9.6) are optional and decode empty.
        if (!read_shape_fields(node, value)) return invalid(error);
        // The whole intent is validated with the document, after the record pass.
        decoded.append(decoded.texts_, std::move(value));
      } else if (type == "deformer") {
        BendIntent value;
        if (!read_common(node, value) || !read_children(node, value.children))
          return invalid(error);
        const auto *properties = node.member("properties");
#include "serialization_deformer_decode.inc"
        decoded.append(decoded.bends_, std::move(value));
