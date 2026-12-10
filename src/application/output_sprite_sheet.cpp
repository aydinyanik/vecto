#include "vecto/application/output_sprite_sheet.hpp"

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <optional>
#include <sstream>
#include <stdexcept>

namespace vecto::application {
namespace {

std::string escaped(const std::string& text) {
  std::ostringstream out;
  for (const unsigned char c : text) {
    switch (c) {
      case '"': out << "\\\""; break;
      case '\\': out << "\\\\"; break;
      case '\n': out << "\\n"; break;
      case '\r': out << "\\r"; break;
      case '\t': out << "\\t"; break;
      default:
        if (c < 0x20) out << "\\u" << std::hex << std::setw(4) << std::setfill('0') << int(c) << std::dec;
        else out << c;
    }
  }
  return out.str();
}

std::int64_t frame_at(const OutputFrameRange& range, std::uint32_t index) {
  return std::int64_t(range.start) + std::int64_t(index) * range.step;
}

std::string frame_name(const std::string& stem, std::int64_t frame) {
  std::ostringstream out;
  out << stem << '_' << (frame < 0 ? "-" : "") << std::setfill('0') << std::setw(4) << (frame < 0 ? -frame : frame);
  return out.str();
}

}  // namespace

SpriteSheetLayout sprite_sheet_layout(std::uint32_t frames, std::uint32_t cell_width, std::uint32_t cell_height,
                                      const core::RasterExportPreset& preset) {
  if (!frames || !cell_width || !cell_height) throw std::runtime_error("A sprite sheet needs at least one frame");
  SpriteSheetLayout layout;
  layout.frames = frames;
  layout.cell_width = cell_width;
  layout.cell_height = cell_height;
  layout.padding = preset.sprite_padding;
  // Auto: the smallest square grid that holds every frame.
  const auto automatic = static_cast<std::uint32_t>(std::ceil(std::sqrt(double(frames))));
  layout.columns = std::clamp<std::uint32_t>(preset.sprite_columns ? preset.sprite_columns : automatic, 1, frames);
  layout.rows = (frames + layout.columns - 1) / layout.columns;
  const auto width = std::uint64_t(layout.columns) * (cell_width + layout.padding) + layout.padding;
  const auto height = std::uint64_t(layout.rows) * (cell_height + layout.padding) + layout.padding;
  if (width > 16384 || height > 16384 || width * height > kMaximumSpriteSheetPixels)
    throw std::runtime_error("Sprite sheet " + std::to_string(width) + " × " + std::to_string(height) +
                             " px exceeds the 16384-pixel side or 16 Mi-pixel limit; use fewer frames, a larger Step, "
                             "a smaller size or other Columns");
  layout.width = static_cast<std::uint32_t>(width);
  layout.height = static_cast<std::uint32_t>(height);
  return layout;
}

std::vector<SpriteSheetTag> sprite_sheet_tags(const core::ArtboardIntent& board, OutputFrameRange range) {
  std::vector<SpriteSheetTag> tags;
  const auto count = output_frame_count(range);
  const double fps = board.timeline.fps;
  for (const auto& marker : board.markers) {
    if (marker.duration.value <= 0 || marker.name.empty()) continue;
    // Markers cover [start, start + duration) in timeline frames.
    const auto first = static_cast<std::int64_t>(std::llround(marker.start.seconds() * fps));
    const auto end = static_cast<std::int64_t>(std::llround((marker.start.seconds() + marker.duration.seconds()) * fps));
    std::optional<std::uint32_t> from, to;
    for (std::uint32_t index = 0; index < count; ++index) {
      const auto frame = frame_at(range, index);
      if (frame < first || frame >= end) continue;
      if (!from) from = index;
      to = index;
    }
    if (from) tags.push_back({marker.name, *from, *to});
  }
  return tags;
}

std::string sprite_sheet_json(const SpriteSheetLayout& layout, const SpriteSheetFrames& frames) {
  const auto duration = static_cast<long long>(std::llround(1000.0 * frames.range.step / std::max(frames.fps, 1e-9)));
  std::ostringstream out;
  out << "{\n  \"frames\": {\n";
  for (std::uint32_t index = 0; index < layout.frames; ++index) {
    out << "    \"" << escaped(frame_name(frames.stem, frame_at(frames.range, index))) << "\": {"
        << "\"frame\": {\"x\": " << layout.cell_x(index) << ", \"y\": " << layout.cell_y(index)
        << ", \"w\": " << layout.cell_width << ", \"h\": " << layout.cell_height << "}, "
        << "\"rotated\": false, \"trimmed\": false, "
        << "\"spriteSourceSize\": {\"x\": 0, \"y\": 0, \"w\": " << layout.cell_width << ", \"h\": " << layout.cell_height
        << "}, \"sourceSize\": {\"w\": " << layout.cell_width << ", \"h\": " << layout.cell_height << "}, "
        << "\"duration\": " << duration << "}" << (index + 1 < layout.frames ? "," : "") << "\n";
  }
  out << "  },\n  \"meta\": {\n"
      << "    \"app\": \"Vecto\",\n    \"version\": \"1.0\",\n"
      << "    \"image\": \"" << escaped(frames.image) << "\",\n"
      << "    \"format\": \"RGBA8888\",\n"
      << "    \"size\": {\"w\": " << layout.width << ", \"h\": " << layout.height << "},\n"
      << "    \"scale\": \"1\",\n    \"frameTags\": [";
  for (std::size_t index = 0; index < frames.tags.size(); ++index) {
    const auto& tag = frames.tags[index];
    out << (index ? ", " : "") << "{\"name\": \"" << escaped(tag.name) << "\", \"from\": " << tag.from
        << ", \"to\": " << tag.to << ", \"direction\": \"forward\"}";
  }
  out << "]\n  }\n}\n";
  return out.str();
}

}  // namespace vecto::application
