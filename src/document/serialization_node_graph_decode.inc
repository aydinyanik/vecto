// The graphs of `owner`, or node groups (each its own owner) when `owner` is null.
// `read_effects(item, graph, owner)` reads a graph's FX node members and
// `read_node_fields(record, node, owner)` a Primitive node's Fields list.
// Settings come from graph records (authored_records.hpp): positional values are
// read with their arrays and stored again where the node carries them.
bool read_node_graphs(const Json& node, std::vector<NodeGraphTag>& destination, std::set<std::string>& identities,
                      std::string& error, std::vector<PendingRecord>& records, const Uuid* owner,
                      const auto& read_record_profile, const auto& read_owned_noise, const auto& read_effects,
                      const auto& read_node_fields, const char* name = "node_graphs") {
      const auto* graphs = node.member(name);
      if (!expect_kind(graphs, Json::Kind::array, "node graphs", error)) return false;
      for (const auto& item : graphs->array) {
        NodeGraphTag graph;
        if (!read_string(item, "id", graph.id, error) || !identities.insert(graph.id.text()).second ||
            !read_string(item, "name", graph.name, error) || !read_bool(item, "enabled", graph.enabled, error)) return false;
        if ((item.member("preset") && !read_string(item, "preset", graph.preset, error)) ||
            (item.member("instance_tag") && (!read_string(item, "instance_owner", graph.instance_owner, error) ||
                                             !read_string(item, "instance_tag", graph.instance_tag, error)))) return false;
        if (!read_graph_sockets(item, "group_inputs", graph.group_inputs, error) ||
            !read_graph_sockets(item, "group_outputs", graph.group_outputs, error) ||
            !read_fx_groups(item, graph.fx_groups, error)) return false;
        // An object graph's FX node members (docs/features/procedural-materials.md, section 4.2).
        if (!read_effects(item, graph, owner)) {
          if (error.empty()) error = "graph FX are invalid";
          return false;
        }
        const auto& graph_owner = owner ? *owner : graph.id;
        const auto* nodes = item.member("nodes");
        if (!expect_kind(nodes, Json::Kind::array, "graph nodes", error)) return false;
        for (const auto& record : nodes->array) {
          PropertyGraphNode entry;
          std::string kind;
          if (!read_string(record, "id", entry.id, error) || !identities.insert(entry.id.text()).second ||
              !read_string(record, "name", entry.name, error) ||
              !read_string(record, "kind", kind, error) ||
              !read_string(record, "settings_source", entry.settings_source, error) ||
              !read_number(record, "x", entry.position.x, error) || !read_number(record, "y", entry.position.y, error)) return false;
          const auto type = std::ranges::find(kGraphNodeTypes, kind, &GraphNodeType::id);
          if (type == kGraphNodeTypes.end()) { error = "unknown graph node type"; return false; }
          entry.kind = type->kind;
          if (record.member("settings_on_card") && !read_bool(record, "settings_on_card", entry.settings_on_card, error)) return false;
          if (const auto* stops = record.member("gradient_stops")) {
            if (!expect_kind(stops, Json::Kind::array, "gradient stops", error)) return false;
            for (const auto& item : stops->array) {
              GradientStop stop;
              double space = 0, interpolation = 0;
              const auto* rgba = item.member("color");
              if (!read_string(item, "id", stop.id, error) || !read_number(item, "offset", stop.offset, error) ||
                  !read_number(item, "space", space, error) || !read_number(item, "interpolation", interpolation, error) ||
                  !read_number(item, "midpoint", stop.midpoint, error) || !rgba || rgba->kind != Json::Kind::array ||
                  rgba->array.size() != 4) {
                if (error.empty()) error = "invalid gradient stop";
                return false;
              }
              std::array<double, 4> channel{};
              for (std::size_t c = 0; c < 4; ++c) {
                if (rgba->array[c].kind != Json::Kind::number) { error = "invalid gradient stop color"; return false; }
                channel[c] = rgba->array[c].number;
              }
              if (space < 0 || space > 255 || interpolation < 0 || interpolation > 4) { error = "invalid gradient stop"; return false; }
              stop.color = Color{channel[0], channel[1], channel[2], channel[3], static_cast<ColorSpace>(int(space))};
              stop.interpolation = static_cast<GradientStopInterpolation>(int(interpolation));
              entry.gradient_stops.push_back(stop);
            }
          }
          // A Material graph Noise's 3D Mapping; absent means the default (identity).
          if (const auto* transform = record.member("noise_transform")) {
            if (!expect_kind(transform, Json::Kind::object, "noise transform", error)) return false;
            const auto read_axes = [&](std::string_view key, std::array<double, 3>& axes) {
              const auto* values = transform->member(key);
              if (!values) return true;
              if (values->kind != Json::Kind::array || values->array.size() != 3) return false;
              for (std::size_t axis = 0; axis < 3; ++axis) {
                if (values->array[axis].kind != Json::Kind::number) return false;
                axes[axis] = values->array[axis].number;
              }
              return true;
            };
            auto& value = entry.noise_transform;
            if (!read_axes("offset", value.offset) || !read_axes("rotation", value.rotation) ||
                !read_axes("scale", value.scale) || !valid_graph_noise_transform(value)) {
              error = "invalid noise transform";
              return false;
            }
          }
          if (const auto* source = record.member("texture_source")) {
            double kind = 0;
            const auto* bounds = source->member("bounds");
            auto& value = entry.texture_source;
            if (!read_number(*source, "kind", kind, error) || !read_string(*source, "target", value.target, error) ||
                !read_string(*source, "channel", value.channel, error) || !bounds || bounds->kind != Json::Kind::array ||
                bounds->array.size() != 4 || kind < 1 || kind > 5 || std::floor(kind) != kind) {
              if (error.empty()) error = "invalid texture source";
              return false;
            }
            std::array<double, 4> rect{};
            for (std::size_t c = 0; c < 4; ++c) {
              if (bounds->array[c].kind != Json::Kind::number) { error = "invalid texture source bounds"; return false; }
              rect[c] = bounds->array[c].number;
            }
            value.kind = static_cast<GraphTextureSourceKind>(int(kind));
            value.bounds = Rect{rect[0], rect[1], rect[2], rect[3]};
            if (value.kind == GraphTextureSourceKind::imported) {
              double texture{};
              if (!read_number(*source, "texture", texture, error) || texture < 0 || texture > 1e9 ||
                  std::floor(texture) != texture) {
                if (error.empty()) error = "invalid texture source";
                return false;
              }
              value.texture = std::uint32_t(texture);
            }
          }
          if (const auto* cell = record.member("data_cell")) {
            auto& value = entry.data_cell;
            double column = -1;
            double key_column = -1;
            if (!read_string(*cell, "source", value.source, error) || !read_string(*cell, "column", value.column.title, error) ||
                !read_number(*cell, "column_position", column, error) ||
                !read_string(*cell, "key_column", value.key_column.title, error) ||
                !read_number(*cell, "key_column_position", key_column, error) ||
                (cell->member("factorize") && !read_bool(*cell, "factorize", value.factorize, error)) ||
                column < -1 || column > 1e7 || std::floor(column) != column || key_column < -1 || key_column > 1e7 ||
                std::floor(key_column) != key_column) {
              if (error.empty()) error = "invalid data cell";
              return false;
            }
            value.column.position = static_cast<std::int32_t>(column);
            value.key_column.position = static_cast<std::int32_t>(key_column);
          }
          if (const auto* choices = record.member("choices")) {
            if (choices->kind != Json::Kind::array || choices->array.size() > kGraphChoiceLimit) {
              error = "invalid choices";
              return false;
            }
            for (const auto& item : choices->array) {
              GraphChoice choice;
              double index = 0;
              if (item.kind != Json::Kind::object || !read_string(item, "value", choice.value, error) ||
                  !read_string(item, "label", choice.label, error) || !read_number(item, "index", index, error) ||
                  std::abs(index) > 1e15 || std::floor(index) != index) {
                if (error.empty()) error = "invalid choice";
                return false;
              }
              choice.index = static_cast<std::int64_t>(index);
              entry.choices.push_back(std::move(choice));
            }
          }
          if (record.member("source_look") && !read_bool(record, "source_look", entry.source_look, error)) return false;
          const std::array<Uuid, 3> ids{graph.id, entry.id};
          const auto queue = [&](AuthoredRecord graph_record, const Json& fields, std::uint32_t index = 0) {
            records.push_back({graph_record, graph_owner, ids, &fields, index});
          };
          const auto profile = [&](const Json* encoded, std::string_view profile_name, std::vector<SplineProfilePoint>& points) {
            return read_record_profile(encoded, points, graph_owner,
                                       "graph.*.*.profile." + std::string(profile_name) + ".point.*.", ids);
          };
          records.push_back({AuthoredRecord::graph_node, graph_owner, ids, &record});
          if (entry.kind == PropertyGraphNodeKind::loop_begin || entry.kind == PropertyGraphNodeKind::loop_end) {
            if (!read_string(record, "loop_partner", entry.loop_partner, error)) return false;
          }
          const auto* inputs = record.member("inputs");
          if (!expect_kind(inputs, Json::Kind::array, "graph inputs", error) || inputs->array.size() < 5 ||
              inputs->array.size() > 4096) return false;
          entry.inputs.resize(inputs->array.size());
          for (std::size_t port = 0; port < entry.inputs.size(); ++port) {
            const auto& input = inputs->array[port];
            if (input.kind != Json::Kind::null && input.kind != Json::Kind::string) return false;
            if (input.kind == Json::Kind::string) entry.inputs[port] = Uuid{input.string};
          }
          const auto read_ports = [&](const char* name, std::vector<std::string>& ports) {
            const auto* values = record.member(name);
            if (!expect_kind(values, Json::Kind::array, name, error) || values->array.size() > 4096) return false;
            for (const auto& value : values->array) {
              if (!expect_kind(&value, Json::Kind::string, name, error)) return false;
              ports.push_back(value.string);
            }
            return true;
          };
          if (!read_ports("input_outputs", entry.input_outputs) || !read_ports("input_properties", entry.input_properties)) return false;
          if (record.member("value_socket")) {
            std::vector<GraphSocketDefinition> sockets;
            if (!read_graph_sockets(record, "value_socket", sockets, error) || sockets.size() != 1) return false;
            entry.value_socket = std::move(sockets.front());
          }
          if (record.member("group_definition")) {
            if (!read_string(record, "group_definition", entry.group_definition, error)) return false;
            const auto* values = record.member("group_values");
            if (!expect_kind(values, Json::Kind::array, "group values", error) || values->array.size() > 4096) return false;
            for (const auto& value : values->array) {
              GraphSocketValue stored;
              if (!read_string(value, "socket", stored.socket, error) || !read_graph_value(value.member("value"), stored.value, error) ||
                  !read_number(value, "y", stored.y, error) || !read_number(value, "z", stored.z, error)) return false;
              const std::array<Uuid, 3> socket{graph.id, entry.id, stored.socket};
              const auto* scalar = value.member("value")->member("value");
              for (const auto& [socket_record, fields] : {std::pair{AuthoredRecord::graph_socket, scalar},
                                                 std::pair{AuthoredRecord::graph_socket_x, scalar},
                                                 std::pair{AuthoredRecord::graph_socket_y, value.member("y")},
                                                 std::pair{AuthoredRecord::graph_socket_z, value.member("z")}})
                records.push_back({socket_record, graph_owner, socket, fields});
              entry.group_values.push_back(std::move(stored));
            }
          }
          if (graph_is_native(entry.kind)) {
            if (!read_string(record, "native_type", entry.native_type, error)) return false;
            const auto native_value_type = graph_native_type(entry);
            const auto* values = record.member("native_values");
            if (!native_value_type || !expect_kind(values, Json::Kind::array, "native values", error)) return false;
            // A Material node saved before settings were appended to its type has fewer values;
            // upgrade_graph_shader_layout gives the rest their defaults.
            const auto stored = values->array.size();
            const auto expected = native_value_type->properties.size();
            if (stored != expected && !(graph_is_shader(entry.kind) && stored < expected)) return false;
            for (std::size_t i = 0; i < values->array.size(); ++i) {
              const auto& value = values->array[i];
              const auto& id = native_value_type->properties[i].id;
              const bool reference = entry.kind == PropertyGraphNodeKind::field &&
                  (id == kFieldImageReference || id == kFieldPathReference || id == kFieldPointReference);
              auto decoded = native_value_type->properties[i].initial;
              const bool valid = std::visit([&](auto& v) {
                using T = std::decay_t<decltype(v)>;
                if constexpr (std::is_same_v<T, bool>) {
                  if (value.kind != Json::Kind::boolean) return false;
                  v = value.boolean;
                } else if constexpr (std::is_same_v<T, std::string>) {
                  // A Field node's empty image, path or point reference is null.
                  if (value.kind == Json::Kind::null && reference) {
                    v.clear();
                    return true;
                  }
                  if (value.kind != Json::Kind::string) return false;
                  v = value.string;
                } else if constexpr (std::is_same_v<T, Color>) {
                  if (value.kind != Json::Kind::string) return false;
                  const auto color = decoded_color(value.string); if (!color) return false; v = *color;
                } else {
                  if (value.kind != Json::Kind::number || !std::isfinite(value.number)) return false;
                  if constexpr (std::is_same_v<T, std::int64_t>)
                    if (std::floor(value.number) != value.number || value.number < native_value_type->properties[i].minimum ||
                        value.number > native_value_type->properties[i].maximum || value.number < double(INT64_MIN) || value.number >= double(INT64_MAX)) return false;
                  v = static_cast<T>(value.number);
                }
                return true;
              }, decoded);
              if (!valid) return false;
              // A valid graph's Field reference is checked only for its form
              // (valid_graph_field), so it may name an object deleted since, which the
              // descriptor's write rejects; it keeps the value read.
              if (const auto index = graph_native_property_name_index(id); index && !reference)
                queue(AuthoredRecord::graph_native, value, *index);
              entry.native_values.push_back(std::move(decoded));
            }
            upgrade_graph_shader_layout(entry);
          }
          if (entry.kind == PropertyGraphNodeKind::trim_curve) {
            const auto* profiles = record.member("trim_profiles");
            if (!expect_kind(profiles, Json::Kind::array, "trim profiles", error) || profiles->array.size() != 3) return false;
            for (std::size_t i = 0; i < 3; ++i) {
              if (!profile(&profiles->array[i], kGraphTrimProfiles[i], entry.trim_profiles[i])) return false;
            }
          }
          if ((entry.kind == PropertyGraphNodeKind::blend_geometry || entry.kind == PropertyGraphNodeKind::curve_map) &&
              !profile(record.member("shape_profile"),
                       entry.kind == PropertyGraphNodeKind::blend_geometry ? "blend-shape" : "curve-map", entry.shape_profile))
            return false;
          if (entry.kind == PropertyGraphNodeKind::field) {
            const auto* profiles = record.member("field_profiles");
            if (!expect_kind(profiles, Json::Kind::array, "field profiles", error) || profiles->array.size() != entry.field_profiles.size()) return false;
            for (std::size_t i = 0; i < entry.field_profiles.size(); ++i)
              if (!profile(&profiles->array[i], kGraphFieldProfiles[i], entry.field_profiles[i])) return false;
          }
          if (entry.kind == PropertyGraphNodeKind::integer || entry.kind == PropertyGraphNodeKind::group_value || entry.kind == PropertyGraphNodeKind::geometry_property) {
            double value{};
            if (!read_number(record, "integer", value, error) || value < -2147483648. || value > 2147483647. || std::floor(value) != value) return false;
            entry.integer = static_cast<std::int64_t>(value);
          }
          if (entry.kind == PropertyGraphNodeKind::fx_stage && record.member("graph_output") &&
              (!read_string(record, "graph_output", entry.string_values[0], error) || !valid_graph_string(entry.string_values[0])))
            return false;
          if (entry.kind == PropertyGraphNodeKind::fx_rasterize && record.member("attribute") &&
              (!read_string(record, "attribute", entry.string_values[0], error) || !valid_graph_string(entry.string_values[0])))
            return false;
          if (entry.kind == PropertyGraphNodeKind::fx_output && record.member("interpretation")) {
            std::string text;
            if (!read_string(record, "interpretation", text, error)) return false;
            const auto interpretation = parse_image_output_mode(text);
            if (!interpretation) { error = "unknown Image Output interpretation"; return false; }
            entry.integer = *interpretation;
            if (!read_bool(record, "main", entry.boolean_values[0], error)) return false;
          }
          // Data images (procedural-materials.md 14): an output's Precision, a source's Interpretation.
          if (entry.kind == PropertyGraphNodeKind::fx_output && record.member("precision")) {
            double bits{};
            if (!read_number(record, "precision", bits, error)) return false;
            if (bits != 8 && bits != 16) { error = "Image Output precision is 8 or 16"; return false; }
            set_image_output_precision(entry, bits == 8 ? ImageOutputPrecision::bits8 : ImageOutputPrecision::bits16);
          }
          if (entry.kind == PropertyGraphNodeKind::fx_output && record.member("normal")) {
            std::string text;
            if (!read_string(record, "normal", text, error)) return false;
            const auto convention = parse_normal_map_enum<NormalMapConvention>(text);
            if (!convention) { error = "Image Output normal is opengl or directx"; return false; }
            set_image_output_normal_convention(entry, *convention);
          }
          if (image_source_node_kind(entry.kind) && record.member("interpretation")) {
            std::string text;
            if (!read_string(record, "interpretation", text, error)) return false;
            const auto interpretation = parse_image_output_interpretation(text);
            if (!interpretation) { error = "unknown image source interpretation"; return false; }
            entry.integer = static_cast<std::int64_t>(*interpretation);
          }
          if (graph_string_parameter(entry.kind, 0)) {
            const auto* values = record.member("strings");
            if (!expect_kind(values, Json::Kind::array, "graph strings", error) || values->array.size() != entry.string_values.size()) return false;
            for (std::size_t i = 0; i < entry.string_values.size(); ++i) {
              if (!expect_kind(&values->array[i], Json::Kind::string, "graph string", error) || !valid_graph_string(values->array[i].string)) return false;
              entry.string_values[i] = values->array[i].string;
              queue(AuthoredRecord::graph_string, values->array[i], static_cast<std::uint32_t>(i));
            }
          }
          if (entry.kind == PropertyGraphNodeKind::boolean || graph_boolean_input(entry.kind, 0)) {
            const auto* values = record.member("booleans");
            if (!expect_kind(values, Json::Kind::array, "graph Boolean values", error) || values->array.size() != entry.boolean_values.size()) return false;
            for (std::size_t i = 0; i < entry.boolean_values.size(); ++i) {
              if (!expect_kind(&values->array[i], Json::Kind::boolean, "graph Boolean value", error)) return false;
              entry.boolean_values[i] = values->array[i].boolean;
              queue(AuthoredRecord::graph_boolean, values->array[i], static_cast<std::uint32_t>(i));
            }
          }
          if (entry.kind == PropertyGraphNodeKind::noise &&
              !read_owned_noise(record.member("noise"), entry.noise, AuthoredRecord::graph_noise, graph_owner,
                                "graph.*.*.noise.remap.point.*.", ids))
            return false;
          if (graph_has_input_values(entry.kind)) {
            const auto* values = record.member("input_values");
            if (!expect_kind(values, Json::Kind::array, "graph input values", error) || values->array.size() != entry.input_values.size()) return false;
            for (std::size_t port = 0; port < entry.input_values.size(); ++port) {
              if (!expect_kind(&values->array[port], Json::Kind::number, "graph input value", error)) return false;
              entry.input_values[port] = values->array[port].number;
              queue(AuthoredRecord::graph_input, values->array[port], static_cast<std::uint32_t>(port));
            }
          }
          if (graph_is_vector_math(entry.kind)) {
            const auto* values = record.member("vectors");
            if (!expect_kind(values, Json::Kind::array, "graph vector defaults", error) || values->array.size() != entry.vector_values.size()) return false;
            for (std::size_t i = 0; i < entry.vector_values.size(); ++i) {
              if (!read_number(values->array[i], "x", entry.vector_values[i].x, error) ||
                  !read_number(values->array[i], "y", entry.vector_values[i].y, error)) return false;
              queue(AuthoredRecord::graph_vector, values->array[i], static_cast<std::uint32_t>(i));
            }
          }
          if (graph_node_has_target(entry)) {
            std::string path;
            if (!read_bool(record, "absolute", entry.reference.absolute, error) ||
                !read_string(record, "target", entry.reference.target, error) ||
                !read_string(record, "path", path, error) ||
                (record.member("scope") && !read_string(record, "scope", entry.scope, error))) return false;
            const auto steps = parse_graph_reference_path(path);
            if (!steps) { error = "invalid graph reference path"; return false; }
            entry.reference.path = *steps;
          }
          if (!read_node_fields(record, entry, owner)) {
            if (error.empty()) error = "graph node Field layers are invalid";
            return false;
          }
          graph.nodes.push_back(std::move(entry));
        }
        if (!valid_node_graph(graph)) { error = "invalid node graph"; return false; }
        // An object graph's image nodes keep their members and the one-way rule (graph_effects.hpp).
        // A Node Group definition holds the members of the nodes inside it under the same rules.
        const bool object_graph = owner && std::string_view(name) == "node_graphs";
        const bool group_graph = std::string_view(name) == "node_groups";
        if (const auto refusal = object_graph || group_graph ? graph_image_refusal(graph) : std::string{};
            !refusal.empty()) {
          error = "invalid graph image nodes: " + refusal;
          return false;
        }
        destination.push_back(std::move(graph));
      }
      return true;
}
