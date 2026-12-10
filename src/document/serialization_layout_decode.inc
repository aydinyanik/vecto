// A layout item's channels are its layout item record, queued in `records`.
bool read_layout_item(const Json& json, LayoutItemIntent& item, const Uuid& owner,
                      std::vector<PendingRecord>& records, std::string& error) {
  if (json.kind != Json::Kind::object) return false;
  records.push_back({AuthoredRecord::layout_item, owner, {}, &json});
  return !json.member("wraps_content") || read_bool(json, "wraps_content", item.wraps_content, error);
}
// Settings, variants and tracks are layout records, queued in `records`; each
// track array entry is one track's record. The whole Layout is validated with
// the document.
bool read_layout(const Json* json, LayoutIntent& layout, const Uuid& owner, std::vector<PendingRecord>& records,
                 std::string& error) {
  if (!expect_kind(json, Json::Kind::object, "Layout", error)) return false;
  const auto tracks = [&](const Json& value, LayoutSettings& settings, const Uuid& variant, AuthoredRecord columns,
                          AuthoredRecord rows) {
    for (const auto& [key, record, output] : {std::tuple{"column_tracks", columns, &settings.column_tracks},
                                              std::tuple{"row_tracks", rows, &settings.row_tracks}}) {
      const auto* entries = value.member(key);
      if (!expect_kind(entries, Json::Kind::array, "Layout tracks", error) || entries->array.size() > kMaxLayoutTracks)
        return false;
      output->resize(entries->array.size());
      for (std::uint32_t index = 0; index < entries->array.size(); ++index) {
        if (entries->array[index].kind != Json::Kind::object) return false;
        records.push_back({record, owner, {variant}, &entries->array[index], index});
      }
    }
    return true;
  };
  if (!tracks(*json, layout.settings, {}, AuthoredRecord::layout_column, AuthoredRecord::layout_row)) return false;
  const auto* variants = json->member("variants");
  if (!expect_kind(variants, Json::Kind::array, "Layout variants", error) || variants->array.size() > 64) return false;
  for (const auto& entry : variants->array) {
    LayoutVariant variant;
    if (!read_string(entry, "id", variant.id, error) || !is_uuid_v7(variant.id) ||
        !read_string(entry, "name", variant.name, error) ||
        !tracks(entry, variant.settings, Uuid{variant.id}, AuthoredRecord::layout_variant_column,
                AuthoredRecord::layout_variant_row)) return false;
    records.push_back({AuthoredRecord::layout_variant, owner, {Uuid{variant.id}}, &entry});
    layout.variants.push_back(std::move(variant));
  }
  records.push_back({AuthoredRecord::layout, owner, {}, json});
  return true;
}
