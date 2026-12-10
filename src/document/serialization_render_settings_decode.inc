bool read_artboard_timeline(const Json& json, TimelineIntent& value, std::string& error, double schema) {
  const auto* timeline = json.member("timeline");
  double start{}, end{};
  if (!expect_kind(timeline, Json::Kind::object, "artboard timeline", error) ||
      !read_number(*timeline, "fps", value.fps, error) ||
      !read_number(*timeline, "start", start, error) || !read_number(*timeline, "end", end, error) ||
      value.fps <= 0 || value.fps > 1000 || std::floor(start) != start || std::floor(end) != end ||
      start > end || start < -1000000000 || end > 1000000000) return false;
  if ((schema >= 91 || timeline->member("shutter_angle")) &&
      !read_number(*timeline, "shutter_angle", value.shutter_angle, error)) return false;
  value.playback_start = static_cast<std::int32_t>(start);
  value.playback_end = static_cast<std::int32_t>(end);
  return true;
}
bool read_render_values(const Json& artboard_json, ArtboardRenderValues& result, std::string& error) {
  ArtboardIntent artboard;
  std::string background;
  if (!read_number(artboard_json, "width", artboard.width, error) ||
      !read_number(artboard_json, "height", artboard.height, error) ||
      !read_string(artboard_json, "background", background, error) ||
      !read_bool(artboard_json, "transparent_background", artboard.transparent_background, error) ||
      !read_artboard_timeline(artboard_json, artboard.timeline, error, Document::schema_version) ||
      !read_output_preset(artboard_json.member("output_preset"), artboard, error, false)) return false;
  const auto color = decoded_color(background);
  if (!color) return false;
  artboard.background = *color;
  constexpr auto schema = Document::schema_version;
  const auto invalid = [&](std::string message) { error = std::move(message); return false; };
#include "artboard_settings_decode.inc"
  result = artboard_render_values(artboard);
  return valid_render_values(result);
}
bool read_render_settings(const Json* json, ArtboardIntent& board, std::string& error) {
  if (!expect_kind(json, Json::Kind::array, "render_settings", error) ||
      json->array.empty() || json->array.size() > 64) return false;
  board.render_settings.clear();
  for (const auto& entry : json->array) {
    RenderSetting setting;
    double frames{}, start{}, end{}, step{}, collision{};
    const auto* r = entry.member("request");
    if (!read_string(entry, "id", setting.id, error) || !read_string(entry, "name", setting.name, error) ||
        !read_bool(entry, "batch_selected", setting.batch_selected, error) ||
        !expect_kind(r, Json::Kind::object, "render request", error) ||
        !read_number(*r, "frames", frames, error) || frames < 0 || frames > 2 || std::floor(frames) != frames ||
        !read_number(*r, "collision", collision, error) || collision < 0 || collision > 3 || std::floor(collision) != collision ||
        !read_number(*r, "start", start, error) || !read_number(*r, "end", end, error) ||
        !read_number(*r, "step", step, error) || start < -1000000000 || end > 1000000000 || start > end ||
        step < 1 || step > 1000000000 || std::floor(start) != start || std::floor(end) != end || std::floor(step) != step ||
        !read_string(*r, "directory", setting.request.directory, error) ||
        !read_string(*r, "filename", setting.request.filename, error) ||
        !read_bool(*r, "otio_sidecar", setting.request.otio_sidecar, error)) return false;
    setting.request.frames = static_cast<RenderFrameMode>(static_cast<unsigned>(frames));
    setting.request.collision = static_cast<RenderCollision>(static_cast<unsigned>(collision));
    setting.request.start = static_cast<std::int64_t>(start); setting.request.end = static_cast<std::int64_t>(end);
    setting.request.step = static_cast<std::int64_t>(step);
    if (const auto* channels = r->member("channels")) {
      if (channels->kind != Json::Kind::array) return false;
      for (const auto& channel : channels->array) {
        if (channel.kind != Json::Kind::string) return false;
        setting.request.channels.push_back(channel.string);
      }
    }
    const auto* inactive = entry.member("inactive");
    if (!inactive) return false;
    if (inactive->kind != Json::Kind::null) {
      if (inactive->kind != Json::Kind::object) return false;
      setting.inactive.emplace();
      if (!read_render_values(*inactive, *setting.inactive, error)) return false;
    }
    board.render_settings.push_back(std::move(setting));
  }
  return valid_render_settings(board);
}
