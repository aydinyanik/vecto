void write_editorial_time(std::ostream& stream, const EditorialTime& t) {
  stream << "{\"value\":" << decimal(t.value) << ",\"rate\":" << decimal(t.rate) << '}';
}
void write_editorial_markers(std::ostream& stream, const std::vector<EditorialMarker>& markers) {
  stream << ",\"markers\":[";
  bool comma{};
  for (const auto& m : markers) {
    stream << (comma ? "," : "") << "{\"id\":\"" << escaped(m.id.text())
           << "\",\"name\":\"" << escaped(m.name) << "\",\"color\":\"" << escaped(m.color) << "\",\"start\":";
    write_editorial_time(stream, m.start); stream << ",\"duration\":";
    write_editorial_time(stream, m.duration); stream << '}'; comma = true;
  }
  stream << ']';
}
void write_editorial(std::ostream& stream, const EditorialContainer& v) {
  stream << ",\"editorial\":{\"origin\":"; write_editorial_time(stream, v.origin);
  stream << ",\"duration\":"; write_editorial_time(stream, v.duration);
  stream << ",\"audio\":" << (v.audio ? "true" : "false");
  write_editorial_markers(stream, v.markers); stream << '}';
}
void write_editorial(std::ostream& stream, const EditorialMedia& v) {
  stream << ",\"editorial\":{\"origin\":"; write_editorial_time(stream, v.origin);
  stream << ",\"missing_reference\":" << (v.missing_reference ? "true" : "false");
  stream << ",\"audio\":" << (v.audio ? "true" : "false");
  write_editorial_markers(stream, v.markers);
  if (v.sequence) {
    const auto& s = *v.sequence;
    stream << ",\"sequence\":{\"prefix\":\"" << escaped(s.prefix) << "\",\"suffix\":\"" << escaped(s.suffix)
           << "\",\"start_frame\":" << s.start_frame << ",\"frame_step\":" << s.frame_step
           << ",\"padding\":" << s.padding << ",\"rate\":" << decimal(s.rate)
           << ",\"missing\":\"" << kImageSequenceMissingNames[static_cast<std::size_t>(s.missing)] << "\"}";
  }
  stream << '}';
}
