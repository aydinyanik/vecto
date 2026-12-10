// A node's field layers (`effect` null, owner: the node) or an effect's (owner: the
// style definition at position `index`), or a graph Primitive node's (`effect`: the graph
// node, owner: the object holding its graph; `graph_node` set). Each layer's channels are fields of its
// field layer record; its kind, parent, name, source field, remap points and
// targets are structure.
void write_field_assignments(std::ostream& stream, const Document& document, const Uuid& owner,
                             const std::vector<FieldAssignment>& assignments, const Uuid* effect = nullptr,
                             std::uint32_t index = 0, bool material_tag = false, bool graph_node = false) {
  stream << '[';
  for (std::size_t position = 0; position < assignments.size(); ++position) {
    if (position) stream << ',';
    const auto& layer = assignments[position];
    stream << "{\"id\":\"" << escaped(layer.id.text()) << "\",\"parent\":";
    if (layer.parent_id) stream << '"' << escaped(layer.parent_id->text()) << '"';
    else stream << "null";
    stream << ",\"kind\":" << static_cast<unsigned>(layer.kind) << ",\"name\":\"" << escaped(layer.name)
           << "\",\"field\":\"" << escaped(layer.field_id.text()) << '"';
    bool first = false;
    const auto ids = effect ? std::array<Uuid, 3>{*effect, layer.id} : std::array<Uuid, 3>{layer.id};
    write_authored_record(stream, document,
                          graph_node ? AuthoredRecord::graph_node_field_layer :
                          material_tag ? AuthoredRecord::material_tag_field_layer : effect ? AuthoredRecord::effect_field_layer : AuthoredRecord::field_layer, owner, ids, ",",
                          first, index);
    stream << ",\"remap\":";
    write_profile(stream, document, owner, graph_node ? "graph_node.*.field.layer.*.point.*." :
                  material_tag ? "surface_material_tag.*.field.layer.*.point.*." : effect ? "effect.*.field.layer.*.point.*." : "field.layer.*.point.*.", ids,
                  layer.remap, index);
    stream << ",\"targets\":[";
    for (std::size_t target = 0; target < layer.target_properties.size(); ++target) {
      if (target) stream << ',';
      stream << '"' << escaped(layer.target_properties[target]) << '"';
    }
    stream << "]}";
  }
  stream << ']';
}
