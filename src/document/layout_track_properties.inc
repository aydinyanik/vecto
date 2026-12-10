namespace {
struct TrackAddress {
  std::string_view variant;
  std::size_t index{};
  bool column{}, weight{};
};
std::optional<TrackAddress> track_address(std::string_view property) {
  if (!property.starts_with("layout.")) return {};
  property.remove_prefix(7);
  TrackAddress result;
  if (property.starts_with("variant.")) {
    property.remove_prefix(8);
    const auto split = property.find(".override.");
    if (split == property.npos) return {};
    result.variant = property.substr(0, split); property.remove_prefix(split + 10);
  }
  result.column = property.starts_with("column.");
  if (!result.column && !property.starts_with("row.")) return {};
  property.remove_prefix(result.column ? 7 : 4);
  const auto split = property.find('.');
  if (split == property.npos || split == 0 || (split > 1 && property.front() == '0')) return {};
  const auto parsed = std::from_chars(property.data(), property.data() + split, result.index);
  if (parsed.ec != std::errc{} || parsed.ptr != property.data() + split || result.index >= kMaxLayoutTracks) return {};
  property.remove_prefix(split + 1);
  if (property != "size" && property != "weight") return {};
  result.weight = property == "weight";
  return result;
}
template<class Layout>
auto* track_settings(Layout& layout, const TrackAddress& address) {
  auto* result = &layout.settings;
  if (!address.variant.empty()) {
    const auto found = std::ranges::find(layout.variants, address.variant, &LayoutVariant::id);
    result = found == layout.variants.end() ? nullptr : &found->settings;
  }
  return result;
}
bool valid_track_value(const AnimationValue& value) {
  const auto* number = std::get_if<double>(&value);
  return number && std::isfinite(*number) && *number >= 0 && *number <= 1000000;
}
void set_track_value(LayoutSettings& settings, const TrackAddress& address, double value) {
  auto& tracks = address.column ? settings.column_tracks : settings.row_tracks;
  if (tracks.size() <= address.index) tracks.resize(address.index + 1);
  (address.weight ? tracks[address.index].weight : tracks[address.index].size) = value;
}
void expand_tracks(const Document& doc, const Uuid& id, LayoutSettings& settings, LayoutSettings& defaults) {
  std::size_t count{};
  if (const auto* children = doc.children_of(id)) for (const auto& child : *children)
    if (const auto* object = doc.object_of(child); object && !doc.find_field(child) && !doc.masks.find(child) &&
        object->layout_item.managed) ++count;
  std::size_t columns{}, rows{};
  if (settings.mode == LayoutMode::row) columns = count;
  if (settings.mode == LayoutMode::column) rows = count;
  if (settings.mode == LayoutMode::grid && count) {
    columns = std::min(count, static_cast<std::size_t>(settings.columns));
    rows = (count + columns - 1) / columns;
  }
  settings.column_tracks.resize(std::max(settings.column_tracks.size(), std::min(columns, kMaxLayoutTracks)));
  settings.row_tracks.resize(std::max(settings.row_tracks.size(), std::min(rows, kMaxLayoutTracks)));
  defaults.column_tracks.resize(settings.column_tracks.size());
  defaults.row_tracks.resize(settings.row_tracks.size());
}
} // namespace
