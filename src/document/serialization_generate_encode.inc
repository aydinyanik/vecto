  for (const auto &generate : document.generate_modifiers_) {
    write_common("generate", generate);
#include "serialization_particle_encode.inc"
    stream << ",\n        \"" << kGenerateKind << "\": \"" << generate_modifier_kind_name(generate.kind) << '"'
           << ",\n        \"" << kGridWidth << "\": " << decimal(generate.grid_width)
           << ",\n        \"" << kGridHeight << "\": " << decimal(generate.grid_height)
           << ",\n        \"flow.noise\": ";
    write_owned_noise(stream, document, AuthoredRecord::node_noise, generate.id, generate.trail_noise,
                      "profile.flow-noise-remap.point.*.");
    stream
#include "serialization_cloner_encode.inc"
        ;
    const auto profile = [&](std::string_view key, std::string_view pattern, const std::vector<SplineProfilePoint>& points) {
      stream << ",\n        \"" << key << "\": ";
      write_profile(stream, document, generate.id, pattern, {}, points);
    };
    profile("trim.count_profile", "profile.trim-count.point.*.", generate.trim.count_profile);
    profile("trim.length_profile", "profile.trim-length.point.*.", generate.trim.length_profile);
    profile("trim.speed_profile", "profile.trim-speed.point.*.", generate.trim.speed_profile);
    if (generate.kind == GenerateModifierKind::trail) {
      profile("trail.thickness_remap", "profile.trail-thickness.point.*.", generate.trail.thickness_remap);
      profile("trail.speed_remap", "profile.trail-speed.point.*.", generate.trail.speed_remap);
    }
    if (generate.kind == GenerateModifierKind::packing)
      stream << ",\n        \"packing.scale_field\": \"" << escaped(generate.packing.scale_field ? generate.packing.scale_field->text() : "") << '\"'
             << ",\n        \"packing.mask_field\": \"" << escaped(generate.packing.mask_field ? generate.packing.mask_field->text() : "") << '\"';
    if (generate.kind == GenerateModifierKind::halftone) {
      profile("halftone.remap", "profile.halftone-remap.point.*.", generate.halftone.remap);
      // Shape Set references, in authored order; absent when empty.
      if (!generate.halftone.shapes.empty()) {
        stream << ",\n        \"halftone.shapes\": [";
        for (std::size_t i = 0; i < generate.halftone.shapes.size(); ++i)
          stream << (i ? "," : "") << '"' << escaped(generate.halftone.shapes[i].text()) << '"';
        stream << ']';
      }
    }
    write_children(generate.children);
    stream << "]"
           << ",\n      \"effector_assignments\": ";
    write_effector_assignments(stream, document, generate.id, generate.cloner_effectors);
    stream << ",\n      \"modifier_field_assignments\": ";
    write_field_assignments(stream, document, generate.id, generate.field_assignments);
    stream << ",\n      \"component_resources\": [";
    for (std::size_t resource_index = 0;
         resource_index < generate.cloner_components.size(); ++resource_index) {
      if (resource_index)
        stream << ',';
      const auto &resource = generate.cloner_components[resource_index];
      stream << "{\"id\":\"" << escaped(resource.id.text()) << "\",\"name\":\""
             << escaped(resource.name)
             << "\",\"domain\":" << static_cast<unsigned>(resource.domain)
             << ",\"kind\":" << static_cast<unsigned>(resource.kind)
             << ",\"topology\":[";
      for (std::size_t index = 0; index < resource.topology_ids.size();
           ++index) {
        if (index)
          stream << ',';
        stream << '"' << escaped(resource.topology_ids[index]) << '"';
      }
      stream << "],\"members\":[";
      for (std::size_t index = 0; index < resource.member_ids.size(); ++index) {
        if (index)
          stream << ',';
        stream << '"' << escaped(resource.member_ids[index]) << '"';
      }
      stream << "],\"weights\":[";
      for (std::size_t index = 0; index < resource.weights.size(); ++index) {
        if (index)
          stream << ',';
        stream << "{\"component\":\""
               << escaped(resource.weights[index].component_id)
               << "\",\"value\":" << decimal(resource.weights[index].value)
               << '}';
      }
      stream << "]}";
    }
    stream << "]"
           << ",\n      \"primary_fill\": {\"id\": \"" << escaped(generate.primary_fill.id.text()) << "\"}"
           << ",\n      \"secondary_fill\": {\"id\": \"" << escaped(generate.secondary_fill.id.text()) << "\"}"
           << ",\n      \"tertiary_fill\": {\"id\": \"" << escaped(generate.tertiary_fill.id.text()) << "\"}\n    }";
    emitted_node = true;
  }
