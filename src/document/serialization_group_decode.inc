bool read_graph_value(const Json* record, AnimationValue& value, std::string& error) {
  if (!expect_kind(record, Json::Kind::object, "graph value", error)) return false;
  double type{}; if (!read_number(*record, "type", type, error)) return false;
  const auto* v = record->member("value"); if (!v) return false;
  if (type == 0 && v->kind == Json::Kind::number && std::isfinite(v->number)) value = v->number;
  else if (type == 1 && v->kind == Json::Kind::number && v->number >= INT32_MIN && v->number <= INT32_MAX && std::floor(v->number) == v->number) value = static_cast<std::int64_t>(v->number);
  else if (type == 2 && v->kind == Json::Kind::boolean) value = v->boolean;
  else if (type == 3 && v->kind == Json::Kind::string && valid_graph_string(v->string)) value = v->string;
  else if (type == 4 && v->kind == Json::Kind::string) {
    const auto color = decoded_color(v->string); if (!color) return false; value = *color;
  } else return false;
  return true;
}
bool read_graph_sockets(const Json& record, const char* name, std::vector<GraphSocketDefinition>& sockets, std::string& error) {
  const auto* list = record.member(name); if (!list) return true;
  if (!expect_kind(list, Json::Kind::array, name, error) || list->array.size() > 4096) return false;
  for (const auto& item : list->array) {
    GraphSocketDefinition spec; double type{};
    if (!read_string(item, "id", spec.id, error) ||
        !read_string(item, "name", spec.name, error) || !read_number(item, "type", type, error) ||
        type < 0 || type > static_cast<double>(GraphSocketType::image) || std::floor(type) != type || !read_graph_value(item.member("initial"), spec.initial, error) ||
        !read_number(item, "y", spec.initial_y, error) || !read_number(item, "z", spec.initial_z, error) || !read_number(item, "minimum", spec.minimum, error) ||
        !read_number(item, "maximum", spec.maximum, error) || !read_string(item, "description", spec.description, error) ||
        !read_string(item, "unit", spec.unit, error) || !read_string(item, "choices", spec.choices, error)) return false;
    spec.type = static_cast<GraphSocketType>(static_cast<int>(type)); sockets.push_back(std::move(spec));
  }
  return true;
}
// An FX Graph's node groups (fx_graph_groups.hpp); absent when it has none.
bool read_fx_groups(const Json& record, std::vector<FxNodeGroup>& groups, std::string& error) {
  const auto* list = record.member("fx_groups");
  if (!list) return true;
  if (!expect_kind(list, Json::Kind::array, "fx_groups", error) || list->array.size() > 4096) return false;
  const auto point = [&](const Json& item, const char* name, Point& at) {
    const auto* pair = item.member(name);
    if (!expect_kind(pair, Json::Kind::array, name, error) || pair->array.size() != 2 ||
        pair->array[0].kind != Json::Kind::number || pair->array[1].kind != Json::Kind::number) {
      error = std::string("invalid ") + name;
      return false;
    }
    at = {pair->array[0].number, pair->array[1].number};
    return true;
  };
  const auto sockets = [&](const Json& item, const char* name, std::vector<FxGroupSocket>& out) {
    const auto* entries = item.member(name);
    if (!expect_kind(entries, Json::Kind::array, name, error) || entries->array.size() > 4096) return false;
    for (const auto& entry : entries->array) {
      FxGroupSocket socket;
      if (!read_string(entry, "node", socket.node, error) || !read_string(entry, "socket", socket.socket, error) ||
          !read_string(entry, "name", socket.name, error)) return false;
      out.push_back(std::move(socket));
    }
    return true;
  };
  for (const auto& item : list->array) {
    FxNodeGroup group;
    if (!read_string(item, "id", group.id, error) || group.id.empty() || !read_string(item, "parent", group.parent, error) ||
        !read_string(item, "name", group.name, error) || !point(item, "position", group.position) ||
        !point(item, "input_position", group.input_position) || !point(item, "output_position", group.output_position) ||
        !sockets(item, "inputs", group.inputs) || !sockets(item, "outputs", group.outputs)) return false;
    const auto* nodes = item.member("nodes");
    if (!expect_kind(nodes, Json::Kind::array, "group nodes", error)) return false;
    for (const auto& node : nodes->array) {
      if (node.kind != Json::Kind::string) { error = "invalid group node"; return false; }
      group.nodes.emplace_back(node.string);
    }
    groups.push_back(std::move(group));
  }
  return true;
}
