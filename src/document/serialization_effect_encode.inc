void write_node_graphs(std::ostream& stream, const Document& document, const std::vector<NodeGraphTag>& graphs,
                       const Uuid* owner, const char* name);
// Style-definition effect: authored values use records; identities, lists,
// group/mask links, opaque unsupported payload and profiles stay structural.
// `hint` is the definition's position, the binding index of its records.
void write_effect_entry(std::ostream &stream, const Document& document, const Uuid& owner,
                        const EffectEntry &effect, std::uint32_t hint) {
  stream << "{\"id\":\"" << escaped(effect.id.text()) << "\",\"type\":\"" << escaped(effect.type_discriminator)
         << "\",\"version\":" << effect.version << ",\"fields\":";
  write_field_assignments(stream, document, owner, effect.fields, &effect.id, hint);
  stream << ",\"group\":\"" << (effect.group ? escaped(effect.group->text()) : "") << '"'
         << ",\"group_name\":\"" << escaped(effect.group_name) << '"'
         << ",\"shadow_offset\":[" << decimal(effect.shadow_offset.x) << ',' << decimal(effect.shadow_offset.y) << ']';
  if (is_ocio_effect(effect.type)) {
    stream << ",\"ocio_config\":\"" << escaped(effect.ocio.config) << '"';
    stream << ",\"ocio_source\":\"" << escaped(effect.ocio.source) << '"';
    stream << ",\"ocio_destination\":\"" << escaped(effect.ocio.destination) << '"';
    stream << ",\"ocio_file\":\"" << escaped(effect.ocio.file) << '"';
    stream << ",\"ocio_look\":\"" << escaped(effect.ocio.look) << '"';
    stream << ",\"ocio_display\":\"" << escaped(effect.ocio.display) << '"';
    stream << ",\"ocio_view\":\"" << escaped(effect.ocio.view) << '"';
    stream << ",\"ocio_named_transform\":\"" << escaped(effect.ocio.named_transform) << '"';
  }
  if (effect.type == EffectType::fx_graph) write_node_graphs(stream, document, {*effect.graph}, &owner, "fx_graph");
  // A Rasterize or Set Appearance node's fills and strokes, records of the object carrying the graph.
  if (graph_appearance_effect(effect.type)) {
    stream << ",\"rasterize_appearance\":[";
    for (std::size_t index = 0; index < effect.rasterize_appearance.size(); ++index) {
      if (index) stream << ',';
      write_appearance_entry(stream, document, owner, effect.rasterize_appearance[index]);
    }
    stream << ']';
  }
  if (effect.type == EffectType::fx_baker)
    stream << ",\"baker_format\":\"" << fx_baker_format_name(effect.fx_baker.format) << "\",\"baker_range\":\""
           << fx_baker_range_name(effect.fx_baker.range) << "\",\"baker_auto_rebake\":"
           << (effect.fx_baker.auto_rebake ? "true" : "false");
  bool first = false;
  write_authored_record(stream, document, AuthoredRecord::effect, owner, {effect.id}, ",", first, hint);
  const auto& frozen_capture = effect.type == EffectType::reaction_diffusion ? effect.reaction_diffusion.frozen
      : effect.type == EffectType::lenia ? effect.lenia.frozen : nullptr;
  if (frozen_capture) {
    // A frozen Live simulation: grid placement plus compressed state and pigment.
    const auto& frozen = *frozen_capture;
    stream << ",\"" << (effect.type == EffectType::lenia ? "lenia_frozen" : "reaction_diffusion_frozen")
           << "\":{\"width\":" << frozen.width << ",\"height\":" << frozen.height
           << ",\"x\":" << decimal(frozen.x) << ",\"y\":" << decimal(frozen.y)
           << ",\"scale\":" << decimal(frozen.scale) << ",\"steps\":" << decimal(frozen.steps)
           << ",\"data\":\"" << encode_reaction_diffusion_frozen(frozen) << "\"}";
  }
  if (effect.type == EffectType::spectral_refraction) {
    stream << ",\"spectral_lights\":";
    write_record_items(stream, document, AuthoredRecord::spectral_light, owner, &effect.id, effect.spectral_refraction.lights, hint);
  }
  if (effect.type == EffectType::lens_flare) {
    const auto saved_precision = stream.precision(17);
    stream << ",\"lens_flare_surface_seed\":" << effect.lens_flare.surface_seed
           << ",\"lens_flare_surface_scale\":" << effect.lens_flare.surface_scale;
    stream.precision(saved_precision);
    stream << ",\"lens_flare_elements\":";
    write_record_items(stream, document, AuthoredRecord::lens_flare_element, owner, &effect.id,
        effect.lens_flare.elements, hint, [&](const LensFlareElement& element) {
          stream << ",\"kind\":\"" << lens_flare_enum_name(element.kind) << "\",\"name\":\""
                 << escaped(element.name) << '"';
          // Group membership (LF-2b), only for grouped elements.
          if (element.group) stream << ",\"group\":\"" << escaped(element.group->text()) << '"';
          // A Textured element's document image (LF-5), only when set.
          if (element.image) stream << ",\"image\":\"" << escaped(element.image->text()) << '"';
          stream << ",\"ramp\":[";
          bool first_stop = true;
          for (const auto& stop : element.ramp) {
            stream << (first_stop ? "" : ",") << "{\"id\":\"" << escaped(stop.id.text()) << '"';
            first_stop = false;
            bool first = false;
            write_authored_record(stream, document, AuthoredRecord::lens_flare_ramp_stop, owner,
                {effect.id, element.id, stop.id}, ",", first, hint);
            stream << '}';
          }
          stream << ']';
          // Response curves (empty when flat), as profiles whose points are records.
          for (const auto& curve : lens_flare_curves()) {
            stream << ",\"" << curve.field << "\":";
            write_profile(stream, document, owner, lens_flare_curve_pattern(curve), {effect.id, element.id},
                          element.*curve.member, hint);
          }
        });
    // Element groups (LF-2b): identity and name are structure, values are records.
    stream << ",\"lens_flare_groups\":";
    write_record_items(stream, document, AuthoredRecord::lens_flare_group, owner, &effect.id, effect.lens_flare.groups,
        hint, [&](const LensFlareGroup& group) { stream << ",\"name\":\"" << escaped(group.name) << '"'; });
    // Occluder slots: stable slot IDs and their objects (an empty object is an empty slot).
    stream << ",\"lens_flare_occluders\":[";
    for (std::size_t index = 0; index < effect.lens_flare_occluders.size(); ++index) {
      const auto& occluder = effect.lens_flare_occluders[index];
      stream << (index ? "," : "") << "{\"id\":\"" << escaped(occluder.id.text()) << "\",\"object\":\""
             << (occluder.object ? escaped(occluder.object->text()) : std::string{}) << "\"}";
    }
    stream << ']';
  }
  if (effect.type == EffectType::halftone) {
    // Shape Set objects in their authored order (structural, never keyed).
    stream << ",\"halftone_shapes\":[";
    for (std::size_t index = 0; index < effect.halftone_shapes.size(); ++index)
      stream << (index ? "," : "") << '"' << escaped(effect.halftone_shapes[index].text()) << '"';
    stream << ']';
  }
  if (const auto* noise = effect_noise(effect)) {
    stream << ",\"noise_remap\":";
    write_profile(stream, document, owner, "effect.*.noise.remap.point.*.", {effect.id}, noise->remap, hint);
  }
  const auto* ramp = effect.type == EffectType::contour_lines ? &effect.contour.stops
      : uses_effect_color_ramp(effect.type) ? &effect.noise_texture.stops : nullptr;
  if (ramp) {
    stream << ",\"ramp_stops\":";
    write_record_items(stream, document, AuthoredRecord::effect_ramp_stop, owner, &effect.id, *ramp, hint);
    stream << ",\"sampling\":";
    write_gradient_sampling(stream, effect.ramp_sampling);
  }
  if (effect.type == EffectType::neighborhood_filter) {
    for (const auto& [key, record] : {std::pair{"neighborhood_weights", AuthoredRecord::neighborhood_weight},
                                      std::pair{"neighborhood_enabled", AuthoredRecord::neighborhood_enabled}}) {
      stream << ",\"" << key << "\":[";
      for (std::uint32_t index = 0; index < kNeighborhoodCells; ++index) {
        bool none = index == 0;
        write_authored_record(stream, document, record, owner, {effect.id}, ",", none, index);
      }
      stream << ']';
    }
  }
  const auto profiles = [&](std::string_view key, const auto& values, std::initializer_list<std::string_view> patterns) {
    stream << ",\"" << key << "\":[";
    for (std::size_t index = 0; index < std::size(values); ++index) {
      if (index) stream << ',';
      write_profile(stream, document, owner, patterns.begin()[index], {effect.id}, values[index], hint);
    }
    stream << ']';
  };
  const auto profile = [&](std::string_view key, std::string_view pattern, const std::vector<SplineProfilePoint>& value) {
    stream << ",\"" << key << "\":";
    write_profile(stream, document, owner, pattern, {effect.id}, value, hint);
  };
  switch (effect.type) {
    case EffectType::swirl:
      profile("swirl_remap", "effect.*.swirl.remap.point.*.", effect.swirl.remap);
      break;
    case EffectType::light_wrap:
      profile("light_wrap_falloff", "effect.*.light_wrap.falloff.point.*.", effect.light_wrap.falloff);
      break;
    case EffectType::distance:
      profile("distance_falloff", "effect.*.distance.falloff.point.*.", effect.distance.falloff);
      break;
    case EffectType::erode_dilate:
      profile("morphology_profile", "effect.*.morphology.profile.point.*.", effect.morphology.profile);
      break;
    case EffectType::auto_gain:
      profile("auto_gain_remap", "effect.*.auto_gain.remap.point.*.", effect.auto_gain.remap);
      break;
    case EffectType::hsv_curves:
      profiles("hsv_curves", effect.hsv.curves,
          {"effect.*.hsv.hue_hue.point.*.", "effect.*.hsv.hue_saturation.point.*.",
           "effect.*.hsv.hue_brightness.point.*.", "effect.*.hsv.luminance_saturation.point.*.",
           "effect.*.hsv.saturation_saturation.point.*.", "effect.*.hsv.saturation_brightness.point.*."});
      break;
    case EffectType::mask:
      stream << ",\"mask_target\":";
      if (effect.mask_target) stream << '"' << effect.mask_target->text() << '"';
      else stream << "null";
      break;
    case EffectType::curves:
      profiles("curves", effect.curves.channels,
               {"effect.*.curves.master.point.*.", "effect.*.curves.red.point.*.", "effect.*.curves.green.point.*.",
                "effect.*.curves.blue.point.*.", "effect.*.curves.alpha.point.*."});
      break;
    case EffectType::bevel_emboss:
      profiles("bevel_profiles", effect.bevel_profiles,
               {"effect.*.bevel.profile.inner.point.*.", "effect.*.bevel.profile.outer.point.*.",
                "effect.*.bevel.profile.gloss.point.*."});
      break;
    case EffectType::echo:
      profiles("echo_profiles", effect.echo_profiles,
               {"effect.*.echo.opacity.point.*.", "effect.*.echo.hue.point.*.", "effect.*.echo.scale.point.*."});
      break;
    case EffectType::contour_lines:
      profile("contour_remap", "effect.*.contour.remap.point.*.", effect.contour.remap);
      break;
    case EffectType::organic_flow:
      profile("source_remap", "effect.*.organic_flow.source_remap.point.*.", effect.organic_flow.source_remap);
      break;
    case EffectType::surface_map:
      profile("surface_response", "effect.*.surface_map.response.point.*.", effect.surface_map.response);
      break;
    default: break;
  }
  stream << ",\"opaque_payload\":\"" << escaped(effect.opaque_payload) << "\"}";
}
