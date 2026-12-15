// A positional node-graph value (authored_records.hpp): from `record`'s field `key`
// where the node carries it, else written by `stored`.
template <class Stored>
void write_graph_element(std::ostream& stream, const Document& document, AuthoredRecord record,
                         std::string_view key, const Uuid& owner, const std::array<Uuid, 3>& ids,
                         std::uint32_t index, Stored&& stored) {
  if (const auto* field = find_authored_record_field(record, key)) {
    const PropertyBinding binding{field->property, ids, index};
    if (const auto value = bound_value(binding, document, owner)) {
      const auto type = field->property->type_of ? field->property->type_of(binding, document, owner)
                                                 : std::optional{field->property->type};
      if (type) {
        write_animation_value(stream, *type, *value);
        return;
      }
    }
  }
  stored();
}
// A Field node's image, path and point references are optional; empty ones are null.
[[nodiscard]] bool graph_field_reference(const PropertyGraphNode& node, std::string_view property) noexcept {
  return node.kind == PropertyGraphNodeKind::field &&
      (property == kFieldImageReference || property == kFieldPathReference || property == kFieldPointReference);
}

// The graphs of `owner`, or node groups (each its own owner) when `owner` is null.
void write_node_graphs(std::ostream& stream, const Document& document, const std::vector<NodeGraphTag>& graphs,
                       const Uuid* owner, const char* name = "node_graphs") {
    stream << ",\n      \"" << name << "\": [";
    for (std::size_t g = 0; g < graphs.size(); ++g) {
      const auto& graph = graphs[g];
      const auto& graph_owner = owner ? *owner : graph.id;
      stream << (g ? "," : "") << "{\"id\":\"" << escaped(graph.id.text())
             << "\",\"name\":\"" << escaped(graph.name) << "\",\"enabled\":"
              << (graph.enabled ? "true" : "false");
      if (!graph.preset.empty()) stream << ",\"preset\":\"" << escaped(graph.preset) << '"';
      if (!graph.instance_tag.empty())
        stream << ",\"instance_owner\":\"" << escaped(graph.instance_owner.text()) << "\",\"instance_tag\":\"" << escaped(graph.instance_tag.text()) << '"';
      write_graph_sockets(stream, "group_inputs", graph.group_inputs);
      write_graph_sockets(stream, "group_outputs", graph.group_outputs);
      if (!graph.fx_groups.empty()) write_fx_groups(stream, graph.fx_groups);
      // A graph's FX node members (graph_effects.hpp); their records belong to the object, or
      // to the Node Group definition for the nodes inside a group.
      if (const auto effects = graph_effects(graph); !effects.empty()) {
        stream << ",\"effects\":[";
        for (std::size_t e = 0; e < effects.size(); ++e) {
          if (e) stream << ',';
          write_effect_entry(stream, document, graph_owner, effects[e], kNoEffectDefinitionHint);
        }
        stream << ']';
      }
      stream << ",\"nodes\":[";
      for (std::size_t n = 0; n < graph.nodes.size(); ++n) {
        const auto& entry = graph.nodes[n];
        const auto& type = *graph_node_type(entry.kind);
        const std::array<Uuid, 3> ids{graph.id, entry.id};
        const auto element = [&](AuthoredRecord record, std::string_view key, std::uint32_t index, auto&& stored) {
          write_graph_element(stream, document, record, key, graph_owner, ids, index, stored);
        };
        const auto profile = [&](std::string_view profile_name, const std::vector<SplineProfilePoint>& points) {
          write_profile(stream, document, graph_owner, "graph.*.*.profile." + std::string(profile_name) + ".point.*.", ids,
                        points);
        };
        stream << (n ? "," : "") << "{\"id\":\"" << escaped(entry.id.text())
               << "\",\"name\":\"" << escaped(entry.name)
               << "\",\"x\":" << decimal(entry.position.x) << ",\"y\":" << decimal(entry.position.y)
               << ",\"kind\":\"" << type.id << "\",\"settings_source\":\"" << escaped(entry.settings_source.text()) << "\",\"inputs\":[";
        for (std::size_t port = 0; port < entry.inputs.size(); ++port) {
          if (port) stream << ',';
          if (entry.inputs[port]) stream << '"' << escaped(entry.inputs[port]->text()) << '"'; else stream << "null";
        }
        stream << ']';
        if (entry.settings_on_card) stream << ",\"settings_on_card\":true";
        // A Material graph Noise's 3D Mapping; the identity is left out.
        if (entry.kind == PropertyGraphNodeKind::noise && entry.noise_transform != GraphNoiseTransform{}) {
          const auto axes = [&](std::string_view key, const std::array<double, 3>& values) {
            stream << '"' << key << "\":[" << decimal(values[0]) << ',' << decimal(values[1]) << ',' << decimal(values[2]) << ']';
          };
          stream << ",\"noise_transform\":{";
          axes("offset", entry.noise_transform.offset);
          stream << ',';
          axes("rotation", entry.noise_transform.rotation);
          stream << ',';
          axes("scale", entry.noise_transform.scale);
          stream << '}';
        }
        // Gradient Ramp stops (Material graphs): id, offset, color, space, interpolation, midpoint.
        if (!entry.gradient_stops.empty()) {
          stream << ",\"gradient_stops\":[" << std::setprecision(17);
          for (std::size_t at = 0; at < entry.gradient_stops.size(); ++at) {
            const auto& stop = entry.gradient_stops[at];
            stream << (at ? "," : "") << "{\"id\":\"" << escaped(stop.id.text()) << "\",\"offset\":" << stop.offset
                   << ",\"color\":[" << stop.color.red << ',' << stop.color.green << ',' << stop.color.blue << ','
                   << stop.color.alpha << "],\"space\":" << int(stop.color.space)
                   << ",\"interpolation\":" << int(stop.interpolation) << ",\"midpoint\":" << stop.midpoint << '}';
          }
          stream << ']';
        }
        // Texture nodes (Material graphs): the source, written only when set.
        if (entry.texture_source.kind != GraphTextureSourceKind::none) {
          const auto& source = entry.texture_source;
          stream << ",\"texture_source\":{\"kind\":" << int(source.kind) << ",\"target\":\""
                 << escaped(source.target.text()) << "\",\"channel\":\"" << escaped(source.channel)
                 << "\",\"bounds\":[" << std::setprecision(17) << source.bounds.x << ',' << source.bounds.y << ','
                 << source.bounds.width << ',' << source.bounds.height << ']';
          if (source.kind == GraphTextureSourceKind::imported) stream << ",\"texture\":" << source.texture;
          stream << '}';
        }
        // Data Table (data-sources.md 8.4): source, Column and Key Column, written only when set.
        if (entry.data_cell != GraphDataCell{}) {
          const auto& cell = entry.data_cell;
          stream << ",\"data_cell\":{\"source\":\"" << escaped(cell.source.text()) << "\",\"column\":\""
                 << escaped(cell.column.title) << "\",\"column_position\":" << cell.column.position
                 << ",\"key_column\":\"" << escaped(cell.key_column.title)
                 << "\",\"key_column_position\":" << cell.key_column.position;
          if (cell.factorize) stream << ",\"factorize\":true";
          stream << '}';
        }
        // Text to Choice: the choice family.
        if (!entry.choices.empty()) {
          stream << ",\"choices\":[";
          for (std::size_t at = 0; at < entry.choices.size(); ++at) {
            const auto& choice = entry.choices[at];
            stream << (at ? "," : "") << "{\"value\":\"" << escaped(choice.value) << "\",\"label\":\""
                   << escaped(choice.label) << "\",\"index\":" << choice.index << '}';
          }
          stream << ']';
        }
        // Object Properties · Geometry: Source Look is on unless stored off.
        if (!entry.source_look && graph_has_reference(entry.kind)) stream << ",\"source_look\":false";
        const auto write_ports = [&](const char* name, const std::vector<std::string>& ports) {
          stream << ",\"" << name << "\":[";
          for (std::size_t i = 0; i < ports.size(); ++i) stream << (i ? "," : "") << '"' << escaped(ports[i]) << '"';
          stream << ']';
        };
        write_ports("input_outputs", entry.input_outputs);
        write_ports("input_properties", entry.input_properties);
        if (entry.value_socket) write_graph_sockets(stream, "value_socket", {*entry.value_socket});
        if (entry.kind == PropertyGraphNodeKind::loop_begin || entry.kind == PropertyGraphNodeKind::loop_end) {
          stream << ",\"loop_partner\":\"" << escaped(entry.loop_partner.text()) << '"';
        }
        // An FX Graph's Input node holds its controls' values (fx_graph.hpp).
        if (!entry.group_definition.empty() || entry.kind == PropertyGraphNodeKind::group_value || graph_has_socket_controls(entry.kind) ||
            (entry.kind == PropertyGraphNodeKind::fx_input && !entry.group_values.empty())) {
          stream << ",\"group_definition\":\"" << escaped(entry.group_definition.text()) << "\",\"group_values\":[";
          for (std::size_t i = 0; i < entry.group_values.size(); ++i) {
            const auto& value = entry.group_values[i];
            const std::array<Uuid, 3> socket{graph.id, entry.id, value.socket};
            const auto axis = [&](AuthoredRecord record, auto&& stored) {
              write_graph_element(stream, document, record, "", graph_owner, socket, 0, stored);
            };
            stream << (i ? "," : "") << "{\"socket\":\"" << escaped(value.socket.text()) << "\",\"value\":{\"type\":"
                   << value.value.index() << ",\"value\":";
            axis(AuthoredRecord::graph_socket, [&] {
              axis(AuthoredRecord::graph_socket_x, [&] { write_graph_scalar(stream, value.value); });
            });
            stream << "},\"y\":";
            axis(AuthoredRecord::graph_socket_y, [&] { stream << decimal(value.y); });
            stream << ",\"z\":";
            axis(AuthoredRecord::graph_socket_z, [&] { stream << decimal(value.z); });
            stream << '}';
          }
          stream << ']';
        }
        if (graph_is_native(entry.kind)) {
          stream << ",\"native_type\":\"" << escaped(entry.native_type) << "\",\"native_values\":[";
          const auto native = graph_native_type(entry);
          for (std::size_t i = 0; i < entry.native_values.size(); ++i) {
            if (i) stream << ',';
            const auto property = native && i < native->properties.size() ? std::string_view{native->properties[i].id}
                                                                           : std::string_view{};
            const auto stored = [&] {
              const auto* text = std::get_if<std::string>(&entry.native_values[i]);
              if (text && text->empty() && graph_field_reference(entry, property)) stream << "null";
              else write_graph_scalar(stream, entry.native_values[i]);
            };
            if (const auto name_index = graph_native_property_name_index(property))
              element(AuthoredRecord::graph_native, "", *name_index, stored);
            else
              stored();
          }
          stream << ']';
        }
        if (entry.kind != PropertyGraphNodeKind::number && graph_has_input_values(entry.kind)) {
          stream << ",\"input_values\":[";
          for (std::uint32_t port = 0; port < entry.input_values.size(); ++port) {
            if (port) stream << ',';
            element(AuthoredRecord::graph_input, "", port, [&] { stream << decimal(entry.input_values[port]); });
          }
          stream << ']';
        }
        if (entry.kind == PropertyGraphNodeKind::integer || entry.kind == PropertyGraphNodeKind::group_value || entry.kind == PropertyGraphNodeKind::geometry_property) stream << ",\"integer\":" << entry.integer;
        // An Image Output's Interpretation and Main mark (procedural-materials.md 5): structure, not animated.
        if (const auto lower = graph_lower_output_name(entry); !lower.empty())
          stream << ",\"graph_output\":\"" << escaped(std::string(lower)) << '"';
        // The attribute a Rasterize Attribute node draws (procedural-materials.md 4.1).
        if (const auto attribute = rasterize_attribute_name(entry); !attribute.empty())
          stream << ",\"attribute\":\"" << escaped(std::string(attribute)) << '"';
        if (entry.kind == PropertyGraphNodeKind::fx_output && (entry.integer || entry.boolean_values[0]))
          stream << ",\"interpretation\":\"" << image_output_mode_name(entry)
                 << "\",\"main\":" << (entry.boolean_values[0] ? "true" : "false");
        // Data images (procedural-materials.md 14): an output's Precision, a source's Interpretation.
        if (entry.kind == PropertyGraphNodeKind::fx_output && image_output_precision(entry) == ImageOutputPrecision::bits8)
          stream << ",\"precision\":8";
        // A Material channel's normal-map convention (procedural-materials.md 8); OpenGL is left out.
        if (image_output_normal_convention(entry) == NormalMapConvention::directx) stream << ",\"normal\":\"directx\"";
        if (image_source_node_kind(entry.kind) && image_source_interpretation(entry) == ImageOutputInterpretation::data)
          stream << ",\"interpretation\":\"data\"";
        if (entry.kind == PropertyGraphNodeKind::trim_curve) {
          stream << ",\"trim_profiles\":[";
          for (std::size_t i = 0; i < entry.trim_profiles.size(); ++i) {
            if (i) stream << ',';
            profile(kGraphTrimProfiles[i], entry.trim_profiles[i]);
          }
          stream << ']';
        }
        if (entry.kind == PropertyGraphNodeKind::blend_geometry || entry.kind == PropertyGraphNodeKind::curve_map) {
          stream << ",\"shape_profile\":";
          profile(entry.kind == PropertyGraphNodeKind::blend_geometry ? "blend-shape" : "curve-map", entry.shape_profile);
        }
        if (entry.kind == PropertyGraphNodeKind::field) {
          stream << ",\"field_profiles\":[";
          for (std::size_t i = 0; i < entry.field_profiles.size(); ++i) {
            if (i) stream << ',';
            profile(kGraphFieldProfiles[i], entry.field_profiles[i]);
          }
          stream << ']';
        }
        if (graph_is_vector_math(entry.kind)) {
          stream << ",\"vectors\":[";
          for (std::uint32_t i = 0; i < entry.vector_values.size(); ++i) {
            stream << (i ? "," : "") << "{\"x\":";
            element(AuthoredRecord::graph_vector, "x", i, [&] { stream << decimal(entry.vector_values[i].x); });
            stream << ",\"y\":";
            element(AuthoredRecord::graph_vector, "y", i, [&] { stream << decimal(entry.vector_values[i].y); });
            stream << '}';
          }
          stream << ']';
        }
        if (graph_string_parameter(entry.kind, 0)) {
          stream << ",\"strings\":[";
          for (std::uint32_t i = 0; i < entry.string_values.size(); ++i) {
            if (i) stream << ',';
            element(AuthoredRecord::graph_string, "", i, [&] { stream << '"' << escaped(entry.string_values[i]) << '"'; });
          }
          stream << ']';
        }
        if (entry.kind == PropertyGraphNodeKind::boolean || graph_boolean_input(entry.kind, 0)) {
          stream << ",\"booleans\":[";
          for (std::uint32_t i = 0; i < entry.boolean_values.size(); ++i) {
            if (i) stream << ',';
            element(AuthoredRecord::graph_boolean, "", i, [&] { stream << (entry.boolean_values[i] ? "true" : "false"); });
          }
          stream << ']';
        }
        if (entry.kind == PropertyGraphNodeKind::noise) {
          stream << ",\"noise\":";
          write_owned_noise(stream, document, AuthoredRecord::graph_noise, graph_owner, entry.noise,
                            "graph.*.*.noise.remap.point.*.", ids);
        }
        if (graph_node_has_target(entry)) {
          stream << ",\"absolute\":" << (entry.reference.absolute ? "true" : "false")
                 << ",\"target\":\"" << escaped(entry.reference.target.text())
                  << "\",\"path\":\"" << escaped(graph_reference_path(entry.reference)) << '"';
          if (!entry.scope.empty()) stream << ",\"scope\":\"" << escaped(entry.scope) << '"';
        }
        // A Primitive node's Fields list; its channels belong to the object (graph_node_fields.hpp).
        if (owner && !entry.field_layers.get().empty()) {
          stream << ",\"field_layers\":";
          write_field_assignments(stream, document, *owner, entry.field_layers.get(), &entry.id, 0, false, true);
        }
        bool first = false;
        write_authored_record(stream, document, AuthoredRecord::graph_node, graph_owner, ids, ",", first);
        stream << '}';
      }
      stream << "]}";
    }
    stream << ']';
}
