// SWATCH-001 document swatches (schema 142). Omitted while empty. Links keep
// canonical typed color addresses; dormant links persist like dormant tracks.
// SWATCH-002 (schema 144): gradient swatch stops and gradient field links. A
// link's resolved stops are a cache of its swatch's, written plainly.
void write_swatch_stops(std::ostream& stream, const std::vector<GradientStop>& stops) {
  stream << '[';
  for (std::size_t index = 0; index < stops.size(); ++index) {
    const auto& stop = stops[index];
    stream << (index ? "," : "") << "{\"id\":\"" << escaped(stop.id.text()) << "\",\"offset\":"
           << decimal(stop.offset) << ",\"color\":\"" << color_serialized(stop.color) << '"';
    // The default Linear interpolation and centered midpoint stay implicit.
    if (stop.interpolation != GradientStopInterpolation::linear)
      stream << ",\"interpolation\":\"" << gradient_stop_interpolation_name(stop.interpolation) << '"';
    if (stop.midpoint != 0.5) stream << ",\"midpoint\":" << decimal(stop.midpoint);
    stream << '}';
  }
  stream << ']';
}

void write_swatches(std::ostream& stream, const Document& document, const DocumentSwatches& state) {
  if (state == DocumentSwatches{}) return;
  stream << ",\n  \"swatches\": {\"groups\":[";
  for (std::size_t index = 0; index < state.groups.size(); ++index) {
    const auto& group = state.groups[index];
    stream << (index ? "," : "") << "{\"id\":\"" << escaped(group.id.text()) << "\",\"name\":\""
           << escaped(group.name) << "\",\"collapsed\":" << (group.collapsed ? "true" : "false") << '}';
  }
  stream << "],\"items\":[";
  for (std::size_t index = 0; index < state.swatches.size(); ++index) {
    const auto& swatch = state.swatches[index];
    stream << (index ? "," : "") << "{\"id\":\"" << escaped(swatch.id.text()) << "\",\"name\":\""
           << escaped(swatch.name) << "\",\"type\":\"" << swatch_type_name(swatch.type)
           << "\",\"kind\":\"" << swatch_kind_name(swatch.kind) << "\",\"group\":\""
           << escaped(swatch.group.text()) << '"';
    // The color and gradient stops are fields of the swatch and swatch stop records.
    bool first = false;
    write_authored_record(stream, document, AuthoredRecord::swatch, swatch.id, {}, ",", first);
    if (swatch.kind == SwatchKind::gradient) {
      stream << ",\"stops\":";
      write_record_items(stream, document, AuthoredRecord::swatch_stop, swatch.id, nullptr, swatch.stops);
    }
    if (swatch.source)  // SWATCH-003 library origin.
      stream << ",\"library\":{\"name\":\"" << escaped(swatch.source->library) << "\",\"swatch\":\""
             << escaped(swatch.source->swatch.text()) << "\"}";
    stream << '}';
  }
  stream << "],\"links\":[";
  for (std::size_t index = 0; index < state.links.size(); ++index) {
    const auto& link = state.links[index];
    stream << (index ? "," : "") << "{\"owner\":\"" << escaped(link.target.owner.text())
           << "\",\"property\":\"" << escaped(link.target.property) << "\",\"swatch\":\""
           << escaped(link.swatch.text()) << "\",\"resolved\":\"" << color_serialized(link.resolved) << "\"}";
  }
  stream << "],\"gradient_links\":[";
  for (std::size_t index = 0; index < state.gradient_links.size(); ++index) {
    const auto& link = state.gradient_links[index];
    stream << (index ? "," : "") << "{\"owner\":\"" << escaped(link.target.owner.text())
           << "\",\"property\":\"" << escaped(link.target.property) << "\",\"swatch\":\""
           << escaped(link.swatch.text()) << "\",\"resolved\":";
    write_swatch_stops(stream, link.resolved);
    stream << '}';
  }
  stream << "],\"recent\":[";
  for (std::size_t index = 0; index < state.recent.size(); ++index)
    stream << (index ? "," : "") << '"' << color_serialized(state.recent[index]) << '"';
  stream << "]}";
}
