#include "vecto/application/recording.hpp"
#include "recording_input_io.hpp"
#include <fstream>
#include <stdexcept>

namespace vecto::application {
std::filesystem::path publish_recording(const std::filesystem::path& source,
    const std::filesystem::path& destination, const RecordingResult& result, bool cursor,
    std::stop_token stop) {
  if (!result.frames || !core::is_uuid_v7(result.take.text()) ||
      !std::filesystem::is_regular_file(source) ||
       (result.input_records && !std::filesystem::is_regular_file(input_path(source))))
    throw std::runtime_error("There is no finalized recording to save");
  if (std::filesystem::exists(destination))
    throw std::runtime_error("That take already exists; choose a new name");
  const auto stage = destination.parent_path() / (".vecto-take-" + core::make_uuid_v7().text());
  if (!std::filesystem::create_directory(stage)) throw std::runtime_error("Cannot create take staging directory");
  try {
    for (const auto& pair : {std::pair{source, stage/"video.webm"}, std::pair{input_path(source), stage/"video.input"}}) {
    if (!result.input_records && pair.first == input_path(source)) continue;
    std::ifstream input(pair.first, std::ios::binary);
    std::ofstream output(pair.second, std::ios::binary);
    std::array<char, 65536> buffer{};
    while (input && output) {
      if (stop.stop_requested()) throw std::runtime_error("Save cancelled");
      input.read(buffer.data(), buffer.size()); output.write(buffer.data(), input.gcount());
    }
    output.flush();
    if (!input.eof() || !output) throw std::runtime_error("Cannot copy recording; check destination space");
    output.close();
    }
    auto cursor_path = source;
    cursor_path.replace_extension(".cursor");
    const bool shapes = result.wayland && result.input_records && std::filesystem::is_regular_file(cursor_path);
    if (shapes) std::filesystem::copy_file(cursor_path, stage / "video.cursor");
    const auto area_json = [](CaptureArea area) {
      return "[" + std::to_string(area.x) + "," + std::to_string(area.y) + "," +
          std::to_string(area.width) + "," + std::to_string(area.height) + "]";
    };
    std::ofstream manifest(stage / "take.json", std::ios::binary);
    manifest << "{\n  \"format\":\"vecto-recording\",\n  \"version\":2,\n  \"video\":\"video.webm\",\n"
        << "  \"take_id\":\"" << result.take.text() << "\",\n  \"input\":\"" << (result.input_records ? "video.input" : "") << "\",\n"
        << "  \"video_sha256\":\"" << recording_digest(stage/"video.webm", stop) << "\",\n"
        << "  \"input_sha256\":\"" << (result.input_records ? recording_digest(stage/"video.input", stop) : "") << "\",\n"
        << "  \"clock\":\"" << (result.wayland ? "steady-microseconds-buffer-acquisition" : result.input_records ? "steady-microseconds+x11-server-milliseconds" : "steady-microseconds") << "\",\n"
        << "  \"coordinates\":\"" << (result.wayland ? "stream-pixels-relative-to-region" : result.input_records ? "desktop-physical-to-video-pixels" : "stream-pixels") << "\",\n"
        << "  \"cursor_baked\":" << (cursor ? "true" : "false") << ",\n"
        << "  \"pointer_samples\":" << (result.input_records && (!result.wayland || !cursor) ? "true" : "false")
        << ",\n  \"button_events\":" << (result.input_records ? "true" : "false") << ",\n"
        << "  \"button_scope\":\"" << (result.wayland ? "clicks inside Vecto" : "global") << "\",\n"
        << "  \"cursor_shapes\":\"" << (shapes ? "video.cursor" : "") << "\",\n"
        << "  \"cursor_shapes_sha256\":\"" << (shapes ? recording_digest(stage/"video.cursor", stop) : "") << "\",\n"
        << "  \"source_type\":" << result.source_type << ",\n"
        << "  \"stream_size\":[" << result.stream_width << "," << result.stream_height << "],\n"
        << "  \"logical_source\":" << area_json(result.logical_source) << ",\n"
        << "  \"pixel_region\":" << area_json(result.pixel_region) << ",\n"
        << "  \"input_records\":" << result.input_records << ",\n"
        << "  \"frames\":" << result.frames << ",\n  \"missed_frames\":" << result.missed_frames << "\n}\n";
    manifest.flush(); if (!manifest) throw std::runtime_error("Cannot write take manifest"); manifest.close();
    if (stop.stop_requested()) throw std::runtime_error("Save cancelled");
    std::filesystem::rename(stage, destination);
    return destination / "video.webm";
  } catch (...) {
    std::error_code ignored; std::filesystem::remove_all(stage, ignored); throw;
  }
}
} // namespace vecto::application
