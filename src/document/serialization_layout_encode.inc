// A layout item's channels are fields of its layout item record.
void write_layout_item(std::ostream& stream, const Document& document, const Uuid& owner,
                       const LayoutItemIntent& item) {
  stream << ",\"layout_item\":{";
  bool first = true;
  write_authored_record(stream, document, AuthoredRecord::layout_item, owner, {}, ",", first);
  if (item.wraps_content) stream << (first ? "" : ",") << "\"wraps_content\":true";
  stream << '}';
}
// Settings, variants and tracks are fields of their layout records; the track
// arrays hold one record per track.
void write_layout(std::ostream& stream, const Document& document, const Uuid& owner, const LayoutIntent& layout) {
  const auto tracks = [&](const LayoutSettings& settings, const Uuid& variant, AuthoredRecord columns,
                          AuthoredRecord rows) {
    for (const auto& [key, record, count] : {std::tuple{"column_tracks", columns, settings.column_tracks.size()},
                                             std::tuple{"row_tracks", rows, settings.row_tracks.size()}}) {
      stream << '"' << key << "\":[";
      for (std::uint32_t index = 0; index < count; ++index) {
        stream << (index ? ",{" : "{");
        bool first = true;
        write_authored_record(stream, document, record, owner, {variant}, ",", first, index);
        stream << '}';
      }
      stream << (record == rows ? "]" : "],");
    }
  };
  stream << ",\"layout\":{";
  tracks(layout.settings, {}, AuthoredRecord::layout_column, AuthoredRecord::layout_row);
  stream << ",\"variants\":[";
  bool first = true;
  for (const auto& variant : layout.variants) {
    if (!first) stream << ',';
    first = false;
    const Uuid id{variant.id};
    stream << "{\"id\":\"" << escaped(variant.id) << "\",\"name\":\"" << escaped(variant.name) << "\",";
    tracks(variant.settings, id, AuthoredRecord::layout_variant_column, AuthoredRecord::layout_variant_row);
    bool none = false;
    write_authored_record(stream, document, AuthoredRecord::layout_variant, owner, {id}, ",", none);
    stream << '}';
  }
  stream << ']';
  bool none = false;
  write_authored_record(stream, document, AuthoredRecord::layout, owner, {}, ",", none);
  stream << '}';
}
