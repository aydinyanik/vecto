#pragma once
#include "vecto/core/animation.hpp"
#include "vecto/core/artboard_settings.hpp"
#include "vecto/core/output_intent.hpp"

#include <algorithm>
#include <string>
#include <vector>

namespace vecto::core {
// Logical canvas intent, independent of output pixel scaling and shared artwork.
struct ArtboardRenderValues final {
  double width{1920}, height{1080};
  Color background{255, 255, 255, 255};
  bool transparent_background{};
  TimelineIntent timeline;
  RasterExportPreset output_preset;
  ArtboardSettings settings;
  friend bool operator==(const ArtboardRenderValues&, const ArtboardRenderValues&) = default;
};
enum class RenderFrameMode : std::uint8_t { current, timeline, custom };
// Saved by index: append new policies only.
enum class RenderCollision : std::uint8_t { stop, rename, skip, overwrite };
struct RenderRequestSettings final {
  RenderFrameMode frames{RenderFrameMode::current};
  std::int64_t start{}, end{299}, step{1};
  std::string directory;
  std::string filename{"{artboard}-{setting}"};
  RenderCollision collision{RenderCollision::overwrite};
  bool otio_sidecar{}; // Delivery option; follows Render Settings local history, not animation.
  // Material channels this configuration writes, one file per channel and frame
  // (procedural-materials.md 11); empty: All. Used only while the artboard holds a Material.
  // Delivery option like the filename: Render Settings local history, not animation.
  std::vector<std::string> channels;
  friend bool operator==(const RenderRequestSettings&, const RenderRequestSettings&) = default;
};
struct RenderSetting final {
  Uuid id{make_uuid_v7()};
  std::string name{"Default"};
  // Exactly one entry has no stored values: its values are the artboard itself.
  // All existing canvas/Artboard Settings edits therefore edit that active entry.
  std::optional<ArtboardRenderValues> inactive;
  RenderRequestSettings request;
  bool batch_selected{}; // Saved output intent, independent of active/editing selection.
  friend bool operator==(const RenderSetting&, const RenderSetting&) = default;
};
[[nodiscard]] inline bool valid_render_values(const ArtboardRenderValues& v) noexcept {
  return valid_artboard_settings(v.settings, v.width, v.height) && valid_color(v.background) &&
      valid_output_preset(v.output_preset) && std::isfinite(v.timeline.fps) &&
      v.timeline.fps > 0 && v.timeline.fps <= 1000 && v.timeline.playback_start >= -1000000000 &&
      v.timeline.playback_end <= 1000000000 && v.timeline.playback_start <= v.timeline.playback_end &&
      std::isfinite(v.timeline.shutter_angle) && v.timeline.shutter_angle >= 0 &&
      v.timeline.shutter_angle <= 360;
}
[[nodiscard]] inline bool valid_render_request(const RenderRequestSettings& r) noexcept {
  return r.frames <= RenderFrameMode::custom && r.collision <= RenderCollision::overwrite &&
      r.start >= -1000000000 && r.end <= 1000000000 && r.start <= r.end &&
      r.step > 0 && r.step <= 1000000000 && r.directory.size() <= 4096 &&
      !r.filename.empty() && r.filename.size() <= 180 && r.channels.size() <= 64 &&
      std::ranges::all_of(r.channels, [](const std::string& name) { return !name.empty() && name.size() <= 256; });
}
} // namespace vecto::core
