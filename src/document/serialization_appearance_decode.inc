    // Embedded brush images decoded so far: shared buffers and the image budget.
    BrushImageDecodeState brush_images;
    // read_gradient_sampling is defined before read_effect (serialization.cpp), which reads FX ramps.
    // Item ids of an entry-record array (stops, dash parts, width points, freeform
    // points); each item's fields are a record queued in `records`.
    // `hint`: an owning style definition's position, the records' binding index.
    std::uint32_t hint = 0;
    const auto read_record_items = [&](const Json* items, AuthoredRecord record, const Uuid& owner,
                                       const Uuid& parent, auto& output, auto&& extra) -> bool {
      if (!items || items->kind != Json::Kind::array) return false;
      for (const auto& item_json : items->array) {
        typename std::remove_cvref_t<decltype(output)>::value_type item;
        if (item_json.kind != Json::Kind::object || !read_string(item_json, "id", item.id, error) ||
            !is_uuid_v7(item.id.text()) || !identities.insert(item.id.text()).second || !extra(item_json, item))
          return false;
        records.push_back({record, owner, {parent, item.id}, &item_json, hint});
        output.push_back(std::move(item));
      }
      return true;
    };
    const auto no_extra = [](const Json&, const auto&) { return true; };
    // An entry of `owner` (a node's base appearance or a style definition): its
    // color, compositing, stroke settings and path-length material channels are an
    // appearance entry record; validity and unknown materials are checked once
    // every record is stored.
    const auto read_entry = [&](const Json& json, AppearanceEntry& entry, const Uuid& owner,
                                std::uint32_t position = 0) -> bool {
      hint = position;
      std::string kind;
      if (json.kind != Json::Kind::object ||
          !read_string(json, "id", entry.id, error) ||
          !is_uuid_v7(entry.id.text()) || !read_string(json, "kind", kind, error)) return false;
      const auto parsed_kind = parse_appearance_entry_kind(kind);
      if (!parsed_kind) return false;
      entry.kind = *parsed_kind;
      if (json.member("part")) {
        std::string part;
        if (!read_string(json, "part", part, error)) return false;
        const auto parsed_part = parse_appearance_part(part);
        if (!parsed_part) return false;
        entry.part = *parsed_part;
      }
      records.push_back({AuthoredRecord::appearance_entry, owner, {entry.id}, &json, hint});
      if (!read_record_items(json.member("dash_pattern"), AuthoredRecord::dash_part, owner, entry.id,
                             entry.dash_pattern, no_extra)) return false;
#include "serialization_brush_decode.inc"
      if (!read_record_items(json.member("stroke_width_profile"), AuthoredRecord::width_point, owner, entry.id,
                             entry.stroke_width_profile, [&](const Json& point, StrokeWidthKnot& knot) {
            return !point.member("contour") ||
                (read_string(point, "contour", knot.contour, error) && is_uuid_v7(knot.contour.text()));
          })) return false;
      const auto* material = json.member("material");
      if (!expect_kind(material, Json::Kind::object, "fill material", error)) return false;
      std::string mapping, extend;
      double version{}, seed{}, octaves{};
      const auto* transform = material->member("mapping_transform");
      if (!read_string(*material, "type", entry.material.type_discriminator, error) ||
          !read_number(*material, "version", version, error) || version < 1.0 ||
          version > 4294967295.0 || std::floor(version) != version ||
          !read_string(*material, "mapping_space", mapping, error) ||
          !expect_kind(transform, Json::Kind::array, "material mapping transform", error) ||
          transform->array.size() != 6U ||
          !read_string(*material, "extend", extend, error) ||
          !read_number(*material, "seed", seed, error) || seed < 0.0 ||
          seed > 4294967295.0 || std::floor(seed) != seed ||
          !read_number(*material, "scale", entry.material.scale, error) ||
          !read_number(*material, "octaves", octaves, error) ||
          !read_number(*material, "lacunarity", entry.material.lacunarity, error) ||
          !read_number(*material, "gain", entry.material.gain, error) ||
          !read_string(*material, "opaque_payload", entry.material.opaque_payload, error))
        return false;
      std::string spacing{"ends"};
      if ((material->member("ramp_offset") && !read_number(*material,"ramp_offset",entry.material.ramp_offset,error)) ||
          (material->member("ramp_scale") && !read_number(*material,"ramp_scale",entry.material.ramp_scale,error)) ||
          (material->member("ramp_pivot") && !read_number(*material,"ramp_pivot",entry.material.ramp_pivot,error)) ||
          (material->member("index_spacing") && !read_string(*material,"index_spacing",spacing,error)) ||
          (material->member("index_reverse") && !read_bool(*material,"index_reverse",entry.material.index_reverse,error))) return false;
      if (const auto parsed = parse_index_gradient_spacing(spacing)) entry.material.index_spacing = *parsed;
      else return false;
      if (const auto* distance = material->member("distance")) {
        if (distance->kind != Json::Kind::number ||
            !is_finite(distance->number) || distance->number <= 0.0) return false;
        entry.material.distance = distance->number;
      }
      if (const auto* source = material->member("sdf_source"); source &&
          source->kind != Json::Kind::null) {
        if (source->kind != Json::Kind::string || !is_uuid_v7(source->string))
          return false;
        entry.material.sdf_source = Uuid{source->string};
      }
      const auto read_sdf_point = [&](std::string_view name, Point& value) {
        const auto* point = material->member(name);
        if (!point) return true;
        if (point->kind != Json::Kind::array || point->array.size() != 2U ||
            point->array[0].kind != Json::Kind::number ||
            point->array[1].kind != Json::Kind::number ||
            !is_finite(point->array[0].number) ||
            !is_finite(point->array[1].number)) return false;
        value = {point->array[0].number, point->array[1].number};
        return true;
      };
      if (!read_sdf_point("sdf_offset", entry.material.sdf_offset) ||
          !read_sdf_point("sdf_scale", entry.material.sdf_scale) ||
          !read_sdf_point("sdf_pivot_offset", entry.material.sdf_pivot_offset))
        return false;
      if (const auto* rotation = material->member("sdf_rotation")) {
        if (rotation->kind != Json::Kind::number || !is_finite(rotation->number))
          return false;
        entry.material.sdf_rotation = rotation->number;
      }
      if (const auto* pivot = material->member("sdf_pivot")) {
        if (pivot->kind != Json::Kind::string) return false;
        const auto parsed = parse_sdf_pivot_mode(pivot->string);
        if (!parsed) return false;
        entry.material.sdf_pivot = *parsed;
      }
      if (const auto* scale_mode = material->member("sdf_scale_mode")) {
        if (scale_mode->kind != Json::Kind::string) return false;
        const auto parsed = parse_sdf_scale_mode(scale_mode->string);
        if (!parsed) return false;
        entry.material.sdf_scale_mode = *parsed;
      }
      if (const auto* curvature = material->member("curvature")) {
        if (curvature->kind != Json::Kind::object) return false;
        auto& settings = entry.material.curvature;
        if (const auto* source = curvature->member("source")) {
          if (source->kind != Json::Kind::string || !is_uuid_v7(source->string)) return false;
          entry.material.curvature_source = Uuid{source->string};
        }
        if (const auto* mapping_json = curvature->member("mapping")) {
          const auto parsed = mapping_json->kind == Json::Kind::string
              ? parse_curvature<CurvatureRampMapping>(mapping_json->string) : std::nullopt;
          if (!parsed) return false;
          entry.material.curvature_mapping = *parsed;
        }
#define VECTO_CURVATURE_NUMBER(S, M, LABEL, LOW, HIGH, SCALE) \
        if (curvature->member(S) && !read_number(*curvature, S, settings.M, error)) return false;
#define VECTO_CURVATURE_CHOICE(S, M, LABEL, TYPE) \
        if (const auto* choice = curvature->member(S)) { \
          const auto parsed = choice->kind == Json::Kind::string ? parse_curvature<TYPE>(choice->string) : std::nullopt; \
          if (!parsed) return false; \
          settings.M = *parsed; \
        }
#include "vecto/core/curvature_properties.inc"
#undef VECTO_CURVATURE_NUMBER
#undef VECTO_CURVATURE_CHOICE
        if (const auto* occluders = curvature->member("occluders")) {
          if (occluders->kind != Json::Kind::array || occluders->array.size() > kMaxCurvatureListEntries) return false;
          for (const auto& occluder : occluders->array) {
            if (occluder.kind != Json::Kind::string || !is_uuid_v7(occluder.string)) return false;
            entry.material.curvature_occluders.emplace_back(occluder.string);
          }
        }
      }
      if (const auto* pattern = material->member("pattern")) {
        if (pattern->kind != Json::Kind::object) return false;
        if (const auto* source = pattern->member("source"); source && source->kind != Json::Kind::null) {
          if (source->kind != Json::Kind::string || !is_uuid_v7(source->string)) return false;
          entry.material.pattern_source = Uuid{source->string};
        }
        std::string placement;
        if (!read_string(*pattern, "mapping", placement, error) || !read_number(*pattern, "scale", entry.material.pattern_scale, error) ||
            !read_number(*pattern, "rotation", entry.material.pattern_rotation, error)) return false;
        const auto mapping_value = parse_pattern_paint_mapping(placement);
        const auto* offset = pattern->member("offset");
        if (!mapping_value || !offset || offset->kind != Json::Kind::array || offset->array.size() != 2U ||
            offset->array[0].kind != Json::Kind::number || offset->array[1].kind != Json::Kind::number) return false;
        entry.material.pattern_mapping = *mapping_value;
        entry.material.pattern_offset = {offset->array[0].number, offset->array[1].number};
      }
      if (const auto* thickness = material->member("thickness")) {
        if (thickness->kind != Json::Kind::object) return false;
        if (const auto* source = thickness->member("source")) {
          if (source->kind != Json::Kind::string || !is_uuid_v7(source->string)) return false;
          entry.material.thickness_source = Uuid{source->string};
        }
#define VECTO_THICKNESS_NUMBER(S, M, LABEL, LOW, HIGH) \
        if (thickness->member(S) && !read_number(*thickness, S, entry.material.thickness.M, error)) return false;
#include "vecto/core/thickness_properties.inc"
#undef VECTO_THICKNESS_NUMBER
      }
      if (const auto* data = material->member("data")) {
        if (data->kind != Json::Kind::object) return false;
        std::string channel;
        if (!read_string(*data, "channel", channel, error) || !read_number(*data, "low", entry.material.data_low, error) ||
            !read_number(*data, "high", entry.material.data_high, error)) return false;
        const auto parsed = parse_data_gradient_channel(channel);
        if (!parsed) return false;
        entry.material.data_channel = *parsed;
      }
      const auto parsed_mapping = parse_mapping_space(mapping);
      const auto parsed_extend = parse_gradient_extend_mode(extend);
      if (!parsed_mapping || !parsed_extend || octaves < 1.0 || octaves > 8.0 ||
          std::floor(octaves) != octaves) return false;
      std::array<double*, 6> components{{
          &entry.material.mapping_transform.a, &entry.material.mapping_transform.b,
          &entry.material.mapping_transform.c, &entry.material.mapping_transform.d,
          &entry.material.mapping_transform.tx, &entry.material.mapping_transform.ty}};
      for (std::size_t index = 0; index < components.size(); ++index) {
        if (transform->array[index].kind != Json::Kind::number ||
            !is_finite(transform->array[index].number)) return false;
        *components[index] = transform->array[index].number;
      }
      entry.material.version = static_cast<std::uint32_t>(version);
      entry.material.seed = static_cast<std::uint32_t>(seed);
      entry.material.octaves = static_cast<std::uint8_t>(octaves);
      entry.material.mapping_space = *parsed_mapping;
      entry.material.extend = *parsed_extend;
      if (const auto* interpolation = material->member("interpolation")) {
        const auto parsed = interpolation->kind == Json::Kind::string
            ? parse_blend_color_space(interpolation->string) : std::nullopt;
        if (!parsed) return false;
        entry.material.interpolation = *parsed;
      }
      if (const auto* route = material->member("longest_hue_route")) {
        if (route->kind != Json::Kind::boolean) return false;
        entry.material.longest_hue_route = route->boolean;
      }
      entry.material.type = parse_fill_material_type(entry.material.type_discriminator);
      // The noise members stay structural; remap points are profile point records
      // when the entry's noise address names this noise.
      const auto read_entry_noise = [&](const Json* noise, ScalarNoiseSettings& target) {
        if (!read_noise(noise, target)) return false;
        queue_profile_points(noise->member("remap"), target.remap, 0, owner, "appearance.entry.*.noise.remap.point.*.",
                             {entry.id}, hint);
        return true;
      };
      if (const auto* noise = material->member("noise")) {
        if (!read_entry_noise(noise, entry.material.noise)) return false;
      }
      if (!read_record_items(material->member("stops"), AuthoredRecord::gradient_stop, owner, entry.id,
                             entry.material.stops, no_extra)) return false;
      if (!read_gradient_sampling(*material, entry.material.sampling)) return false;
      if (const auto* points = material->member("freeform_points");
          points && (points->array.size() > 16U ||
                     !read_record_items(points, AuthoredRecord::freeform_point, owner, entry.id,
                                        entry.material.freeform_points, no_extra))) return false;
      if (entry.material.type != FillMaterialType::unknown) entry.material.opaque_payload.clear();
      const auto* length_material = json.member("path_length_material");
      if (!length_material) return false;
      if (length_material->kind != Json::Kind::null) {
        if (length_material->kind != Json::Kind::object) return false;
        PathLengthMaterialIntent path_material;
        double material_version{};
        if (!read_string(*length_material, "type", path_material.type_discriminator, error) ||
            !read_number(*length_material, "version", material_version, error) || material_version < 1.0 ||
            material_version > 4294967295.0 || std::floor(material_version) != material_version ||
            !read_string(*length_material, "opaque_payload", path_material.opaque_payload, error) ||
            !read_entry_noise(length_material->member("noise"), path_material.noise) ||
            !read_gradient_sampling(*length_material, path_material.sampling))
          return false;
        path_material.schema_version = static_cast<std::uint32_t>(material_version);
        path_material.kind = path_material.type_discriminator == "path_length"
            ? PathLengthMaterialKind::path_length : PathLengthMaterialKind::unknown;
        // An unknown material keeps its payload and no stops.
        if (path_material.kind == PathLengthMaterialKind::unknown) {
          if (!length_material->member("stops")) return false;
        } else {
          path_material.opaque_payload.clear();
          if (!read_record_items(length_material->member("stops"), AuthoredRecord::path_gradient_stop, owner,
                                 entry.id, path_material.stops, no_extra)) return false;
        }
        entry.path_length_material = std::move(path_material);
      }
      return true;
    };
