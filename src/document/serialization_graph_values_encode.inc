// Shared values and exposed sockets of node graphs.
void write_graph_scalar(std::ostream& stream, const AnimationValue& value) {
  std::visit([&](const auto& v) {
    using T = std::decay_t<decltype(v)>;
    if constexpr (std::is_same_v<T, std::string>) stream << '"' << escaped(v) << '"';
    else if constexpr (std::is_same_v<T, Color>) stream << '"' << escaped(color_serialized(v)) << '"';
    else if constexpr (std::is_same_v<T, bool>) stream << (v ? "true" : "false");
    else stream << decimal(static_cast<double>(v));
  }, value);
}
void write_graph_value(std::ostream& stream, const AnimationValue& value) {
  stream << "{\"type\":" << value.index() << ",\"value\":";
  write_graph_scalar(stream, value);
  stream << '}';
}
void write_graph_sockets(std::ostream& stream, const char* name, const std::vector<GraphSocketDefinition>& sockets) {
  stream << ",\"" << name << "\":[";
  for (std::size_t i = 0; i < sockets.size(); ++i) {
    const auto& s = sockets[i];
    stream << (i ? "," : "") << "{\"id\":\"" << escaped(s.id.text()) << "\",\"name\":\"" << escaped(s.name)
        << "\",\"type\":" << static_cast<int>(s.type) << ",\"initial\":";
    write_graph_value(stream, s.initial);
    stream << ",\"y\":" << decimal(s.initial_y) << ",\"z\":" << decimal(s.initial_z) << ",\"minimum\":" << decimal(s.minimum) << ",\"maximum\":" << decimal(s.maximum)
        << ",\"description\":\"" << escaped(s.description) << "\",\"unit\":\"" << escaped(s.unit) << "\",\"choices\":\"" << escaped(s.choices) << "\"}";
  }
  stream << ']';
}
// An FX Graph's node groups (fx_graph_groups.hpp).
void write_fx_groups(std::ostream& stream, const std::vector<FxNodeGroup>& groups) {
  const auto ids = [&](const std::vector<Uuid>& list) {
    stream << '[';
    for (std::size_t i = 0; i < list.size(); ++i) stream << (i ? "," : "") << '"' << escaped(list[i].text()) << '"';
    stream << ']';
  };
  const auto sockets = [&](const char* name, const std::vector<FxGroupSocket>& list) {
    stream << ",\"" << name << "\":[";
    for (std::size_t i = 0; i < list.size(); ++i)
      stream << (i ? "," : "") << "{\"node\":\"" << escaped(list[i].node.text()) << "\",\"socket\":\""
             << escaped(list[i].socket) << "\",\"name\":\"" << escaped(list[i].name) << "\"}";
    stream << ']';
  };
  const auto point = [&](const char* name, Point at) {
    stream << ",\"" << name << "\":[" << decimal(at.x) << ',' << decimal(at.y) << ']';
  };
  stream << ",\"fx_groups\":[";
  for (std::size_t g = 0; g < groups.size(); ++g) {
    const auto& group = groups[g];
    stream << (g ? "," : "") << "{\"id\":\"" << escaped(group.id.text()) << "\",\"parent\":\""
           << escaped(group.parent.text()) << "\",\"name\":\"" << escaped(group.name) << '"';
    point("position", group.position);
    point("input_position", group.input_position);
    point("output_position", group.output_position);
    stream << ",\"nodes\":";
    ids(group.nodes);
    sockets("inputs", group.inputs);
    sockets("outputs", group.outputs);
    stream << '}';
  }
  stream << ']';
}
