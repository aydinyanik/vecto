// Included by serialization.cpp inside read_effect: the structure of an effect entry of
// `owner` (a Style definition, or the object carrying a graph's FX node member). Values
// are descriptor records; structure/identities are decoded before storage. `position` is
// the binding index of its records.
{
  const auto* parent = effect_json.member("group");
  if (!parent || parent->kind != Json::Kind::string ||
      (!parent->string.empty() && !is_uuid_v7(parent->string)) ||
      !read_string(effect_json, "group_name", effect.group_name, error))
    return invalid(error.empty() ? "FX group must be a UUID string" : error);
  if (!parent->string.empty()) effect.group = Uuid{parent->string};
  // An FX Graph's graph (fx_graph.hpp). Its id and member node ids repeat effect ids, so
  // they are not document identities of their own; validation checks the membership.
  if (effect.type == EffectType::fx_graph) {
    std::vector<NodeGraphTag> graphs;
    std::set<std::string> graph_identities;
    if (!read_node_graphs(effect_json, graphs, graph_identities, error, records, &owner, read_record_profile,
                          read_owned_noise, no_graph_effects, no_node_fields, "fx_graph") || graphs.size() != 1)
      return invalid(error.empty() ? "FX Graph needs exactly one graph" : error);
    effect.graph = std::move(graphs.front());
  }
  if (graph_appearance_effect(effect.type)) {
    const auto* fills = effect_json.member("rasterize_appearance");
    if (!fills || fills->kind != Json::Kind::array) return invalid("A node's fills and strokes must be an array");
    pending_rasterize.push_back({owner, effect.id, fills});
  }
  const auto* offset = effect_json.member("shadow_offset");
  if (!expect_kind(offset, Json::Kind::array, "shadow_offset", error) || offset->array.size() != 2 ||
      offset->array[0].kind != Json::Kind::number || offset->array[1].kind != Json::Kind::number)
    return invalid(error.empty() ? "shadow_offset is invalid" : error);
  effect.shadow_offset = {offset->array[0].number, offset->array[1].number};
  if (is_ocio_effect(effect.type)) {
    if (!read_string(effect_json, "ocio_config", effect.ocio.config, error) ||
        !read_string(effect_json, "ocio_source", effect.ocio.source, error) ||
        !read_string(effect_json, "ocio_destination", effect.ocio.destination, error) ||
        !read_string(effect_json, "ocio_file", effect.ocio.file, error) ||
        !read_string(effect_json, "ocio_look", effect.ocio.look, error) ||
        !read_string(effect_json, "ocio_display", effect.ocio.display, error) ||
        !read_string(effect_json, "ocio_view", effect.ocio.view, error) ||
        !read_string(effect_json, "ocio_named_transform", effect.ocio.named_transform, error))
      return invalid("Invalid OCIO resource selection");
  }
  if (effect.type == EffectType::fx_baker) {
    std::string format, range;
    const auto* auto_rebake = effect_json.member("baker_auto_rebake");
    if (!read_string(effect_json, "baker_format", format, error) || !read_string(effect_json, "baker_range", range, error) ||
        !auto_rebake || auto_rebake->kind != Json::Kind::boolean) return invalid("Invalid FX Baker settings");
    const auto parsed_format = parse_fx_baker_format(format);
    const auto parsed_range = parse_fx_baker_range(range);
    if (!parsed_format || !parsed_range) return invalid("Invalid FX Baker settings");
    effect.fx_baker = {*parsed_format, *parsed_range, auto_rebake->boolean};
  }
  if (effect.type == EffectType::reaction_diffusion || effect.type == EffectType::lenia) {
    const bool lenia = effect.type == EffectType::lenia;
    if (const auto* frozen = effect_json.member(lenia ? "lenia_frozen" : "reaction_diffusion_frozen")) {
      double width{}, height{}, x{}, y{}, scale{}, steps{};
      std::string data;
      if (frozen->kind != Json::Kind::object || !read_number(*frozen, "width", width, error) ||
          !read_number(*frozen, "height", height, error) || !read_number(*frozen, "x", x, error) ||
          !read_number(*frozen, "y", y, error) || !read_number(*frozen, "scale", scale, error) ||
          !read_number(*frozen, "steps", steps, error) || !read_string(*frozen, "data", data, error))
        return invalid(error.empty() ? "Invalid frozen simulation" : error);
      if (width < 1 || width > 8192 || height < 1 || height > 8192 ||
          std::floor(width) != width || std::floor(height) != height)
        return invalid("Invalid frozen simulation dimensions");
      auto decoded = decode_reaction_diffusion_frozen(int(width), int(height), x, y, scale, steps, data);
      if (!decoded) return invalid(lenia ? "Invalid frozen Lenia" : "Invalid frozen Reaction Diffusion");
      (lenia ? effect.lenia.frozen : effect.reaction_diffusion.frozen) = std::move(decoded);
    }
  }
  // An effect of an unknown type carries no channels; it keeps its payload.
  if (effect.type != EffectType::unknown)
    records.push_back({AuthoredRecord::effect, owner, {effect.id}, &effect_json, position});
  if (effect.type == EffectType::spectral_refraction) {
    if (!read_spectral_light_structure(effect_json, effect.spectral_refraction, identities)) return invalid("Spectral light list is invalid or duplicated");
    for (std::size_t i = 0; i < effect.spectral_refraction.lights.size(); ++i)
      records.push_back({AuthoredRecord::spectral_light, owner, {effect.id, effect.spectral_refraction.lights[i].id}, &effect_json.member("spectral_lights")->array[i], position});
  }
  if (effect.type == EffectType::halftone) {
    // Shape Set objects; a file without the list has none.
    if (const auto* shapes = effect_json.member("halftone_shapes")) {
      if (shapes->kind != Json::Kind::array || shapes->array.size() > kHalftoneMaxGlyphs)
        return invalid("Halftone Shape Set is invalid");
      for (const auto& item : shapes->array) {
        if (item.kind != Json::Kind::string || !is_uuid_v7(item.string)) return invalid("Halftone Shape Set is invalid");
        effect.halftone_shapes.push_back(Uuid{item.string});
      }
      if (!valid_halftone_shape_list(effect.halftone_shapes)) return invalid("Halftone Shape Set is duplicated");
    }
  }
  if (effect.type == EffectType::lens_flare) {
    if (!read_lens_flare_structure(effect_json, effect.lens_flare, identities))
      return invalid("Lens Flare element list is invalid or duplicated");
    if (!read_lens_flare_occluders(effect_json, effect.lens_flare_occluders, identities))
      return invalid("Lens Flare occluder list is invalid or duplicated");
    const auto& elements_json = effect_json.member("lens_flare_elements")->array;
    for (std::size_t i = 0; i < effect.lens_flare.elements.size(); ++i) {
      auto& element = effect.lens_flare.elements[i];
      records.push_back({AuthoredRecord::lens_flare_element, owner, {effect.id, element.id}, &elements_json[i], position});
      // Response curves (LF-2a); a file without them keeps every curve flat.
      for (const auto& curve : lens_flare_curves())
        if (const auto* points = elements_json[i].member(curve.field);
            points && !read_record_profile(points, element.*curve.member, owner, lens_flare_curve_pattern(curve),
                                           {effect.id, element.id}, position))
          return invalid("Lens Flare response curve is invalid");
      const auto& stops_json = elements_json[i].member("ramp")->array;
      for (std::size_t s = 0; s < element.ramp.size(); ++s)
        records.push_back({AuthoredRecord::lens_flare_ramp_stop, owner, {effect.id, element.id, element.ramp[s].id},
                           &stops_json[s], position});
    }
    // Element groups (LF-2b); a file without them has none.
    if (const auto* groups_json = effect_json.member("lens_flare_groups"))
      for (std::size_t i = 0; i < effect.lens_flare.groups.size(); ++i)
        records.push_back({AuthoredRecord::lens_flare_group, owner, {effect.id, effect.lens_flare.groups[i].id},
                           &groups_json->array[i], position});
  }
  if (auto* noise = effect_noise(effect);
      noise && !read_record_profile(effect_json.member("noise_remap"), noise->remap, owner,
                                    "effect.*.noise.remap.point.*.", {effect.id}, position))
    return invalid("effect noise remap is invalid");
  auto* ramp = effect.type == EffectType::contour_lines ? &effect.contour.stops
      : uses_effect_color_ramp(effect.type) ? &effect.noise_texture.stops : nullptr;
  if (ramp) {
    const auto* stops = effect_json.member("ramp_stops");
    if (!expect_kind(stops, Json::Kind::array, "effect ramp stops", error)) return invalid(error);
    for (const auto& stop_json : stops->array) {
      GradientStop stop;
      if (stop_json.kind != Json::Kind::object || !read_string(stop_json, "id", stop.id, error) ||
          !is_uuid_v7(stop.id.text()) || !identities.insert(stop.id.text()).second)
        return invalid("effect ramp stop is invalid or duplicated");
      records.push_back({AuthoredRecord::effect_ramp_stop, owner, {effect.id, stop.id}, &stop_json, position});
      ramp->push_back(std::move(stop));
    }
    if (!read_gradient_sampling(effect_json, effect.ramp_sampling)) return invalid("effect ramp sampling is invalid");
  }
  if (effect.type == EffectType::neighborhood_filter)
    for (const auto& [key, record] : {std::pair{"neighborhood_weights", AuthoredRecord::neighborhood_weight},
                                      std::pair{"neighborhood_enabled", AuthoredRecord::neighborhood_enabled}}) {
      const auto* cells = effect_json.member(key);
      if (!expect_kind(cells, Json::Kind::array, key, error) || cells->array.size() != kNeighborhoodCells)
        return invalid(error.empty() ? "Neighborhood cells are invalid" : error);
      for (std::uint32_t index = 0; index < kNeighborhoodCells; ++index)
        records.push_back({record, owner, {effect.id}, &cells->array[index], index});
    }
  const auto profiles = [&](std::string_view key, auto& values, std::initializer_list<std::string_view> patterns) {
    const auto* encoded = effect_json.member(key);
    if (!expect_kind(encoded, Json::Kind::array, key, error) || encoded->array.size() != std::size(values))
      return false;
    for (std::size_t index = 0; index < std::size(values); ++index)
      if (!read_record_profile(&encoded->array[index], values[index], owner, patterns.begin()[index],
                               {effect.id}, position)) return false;
    return true;
  };
  const auto profile = [&](std::string_view key, std::string_view pattern, std::vector<SplineProfilePoint>& value) {
    return read_record_profile(effect_json.member(key), value, owner, pattern, {effect.id}, position);
  };
  bool structure = true;
  switch (effect.type) {
    case EffectType::swirl: structure = profile("swirl_remap", "effect.*.swirl.remap.point.*.", effect.swirl.remap); break;
    case EffectType::light_wrap:
      structure = profile("light_wrap_falloff", "effect.*.light_wrap.falloff.point.*.", effect.light_wrap.falloff);
      break;
    case EffectType::distance:
      structure = profile("distance_falloff", "effect.*.distance.falloff.point.*.", effect.distance.falloff);
      break;
    case EffectType::erode_dilate:
      structure = profile("morphology_profile", "effect.*.morphology.profile.point.*.", effect.morphology.profile);
      break;
    case EffectType::auto_gain:
      structure = profile("auto_gain_remap", "effect.*.auto_gain.remap.point.*.", effect.auto_gain.remap);
      break;
    case EffectType::hsv_curves:
      structure = profiles("hsv_curves", effect.hsv.curves,
          {"effect.*.hsv.hue_hue.point.*.", "effect.*.hsv.hue_saturation.point.*.",
           "effect.*.hsv.hue_brightness.point.*.", "effect.*.hsv.luminance_saturation.point.*.",
           "effect.*.hsv.saturation_saturation.point.*.", "effect.*.hsv.saturation_brightness.point.*."});
      break;
    case EffectType::mask:
      if (const auto* target = effect_json.member("mask_target");
          !target || (target->kind != Json::Kind::null &&
                      (target->kind != Json::Kind::string || !is_uuid_v7(target->string)))) structure = false;
      else if (target->kind == Json::Kind::string) effect.mask_target = Uuid{target->string};
      break;
    case EffectType::curves:
      structure = profiles("curves", effect.curves.channels,
                           {"effect.*.curves.master.point.*.", "effect.*.curves.red.point.*.",
                            "effect.*.curves.green.point.*.", "effect.*.curves.blue.point.*.",
                            "effect.*.curves.alpha.point.*."});
      break;
    case EffectType::bevel_emboss:
      structure = profiles("bevel_profiles", effect.bevel_profiles,
                           {"effect.*.bevel.profile.inner.point.*.", "effect.*.bevel.profile.outer.point.*.",
                            "effect.*.bevel.profile.gloss.point.*."});
      break;
    case EffectType::echo:
      structure = profiles("echo_profiles", effect.echo_profiles,
                           {"effect.*.echo.opacity.point.*.", "effect.*.echo.hue.point.*.",
                            "effect.*.echo.scale.point.*."});
      break;
    case EffectType::contour_lines:
      structure = profile("contour_remap", "effect.*.contour.remap.point.*.", effect.contour.remap);
      break;
    case EffectType::organic_flow:
      structure = profile("source_remap", "effect.*.organic_flow.source_remap.point.*.", effect.organic_flow.source_remap);
      break;
    case EffectType::surface_map:
      structure = profile("surface_response", "effect.*.surface_map.response.point.*.", effect.surface_map.response);
      break;
    default: break;
  }
  if (!structure) return invalid(error.empty() ? "effect structure is invalid" : error);
}
