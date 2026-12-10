bool read_editorial_time(const Json& json, std::string_view name, EditorialTime& time, std::string& error) {
  const auto* t = json.member(name);
  return expect_kind(t, Json::Kind::object, name, error) &&
      read_number(*t, "value", time.value, error) && read_number(*t, "rate", time.rate, error) && valid_editorial_time(time);
}
bool read_editorial_markers(const Json& json, std::vector<EditorialMarker>& markers, std::string& error) {
  const auto* array = json.member("markers");
  if (!expect_kind(array, Json::Kind::array, "editorial markers", error) || array->array.size() > 10000) return false;
  std::unordered_set<std::string> ids;
  for (const auto& item : array->array) {
    EditorialMarker m;
    if (!read_string(item, "id", m.id, error) || !ids.insert(m.id.text()).second ||
        !read_string(item, "name", m.name, error) || !read_string(item, "color", m.color, error) ||
        !read_editorial_time(item, "start", m.start, error) || !read_editorial_time(item, "duration", m.duration, error)) return false;
    markers.push_back(std::move(m));
  }
  return valid_editorial_markers(markers);
}
bool read_editorial(const Json& json, std::optional<EditorialContainer>& result, std::string& error) {
  const auto* v = json.member("editorial");
  if (!v) return true;
  result.emplace();
  return read_editorial_time(*v, "origin", result->origin, error) &&
      read_editorial_time(*v, "duration", result->duration, error) &&
      read_bool(*v, "audio", result->audio, error) &&
      read_editorial_markers(*v, result->markers, error) && valid_editorial(*result);
}
bool read_editorial(const Json& json, std::optional<EditorialMedia>& result, std::string& error) {
  const auto* v = json.member("editorial");
  if (!v) return true;
  result.emplace();
  if (!read_editorial_time(*v, "origin", result->origin, error) ||
      !read_bool(*v, "missing_reference", result->missing_reference, error) ||
      !read_bool(*v, "audio", result->audio, error) ||
      !read_editorial_markers(*v, result->markers, error)) return false;
  if (const auto* seq = v->member("sequence")) {
    auto& s = result->sequence.emplace();
    double start{}, step{}, padding{};
    if (!read_string(*seq, "prefix", s.prefix, error) || !read_string(*seq, "suffix", s.suffix, error) ||
        !read_number(*seq, "start_frame", start, error) || !read_number(*seq, "frame_step", step, error) ||
        !read_number(*seq, "padding", padding, error) || !read_number(*seq, "rate", s.rate, error) ||
        std::floor(start) != start || std::abs(start) > 1000000000 || std::floor(step) != step || step < 1 || step > 1000000 ||
        std::floor(padding) != padding || padding < 0 || padding > 16) return false;
    s.start_frame = static_cast<std::int32_t>(start); s.frame_step = static_cast<std::int32_t>(step);
    s.padding = static_cast<std::int32_t>(padding);
    std::string missing;
    if (!read_string(*seq, "missing", missing, error)) return false;
    const auto mode = std::ranges::find(kImageSequenceMissingNames, missing);
    if (mode == kImageSequenceMissingNames.end()) return false;
    s.missing = static_cast<ImageSequenceMissing>(mode - kImageSequenceMissingNames.begin());
  }
  return valid_editorial(*result);
}
