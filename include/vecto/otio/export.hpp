#pragma once
#include "vecto/core/av1_settings.hpp"
#include <cstdint>
#include <string>

namespace vecto::otio {
// Native delivery values only. SDK objects never enter the document or output queue.
struct RenderedShot {
  std::string name;
  std::int32_t first_frame{};
  std::int32_t frame_step{1};
  unsigned frame_count{};
  // Captured scene FPS; movies play frame_count samples at fps / frame_step.
  double fps{};
  std::string artboard, render_setting;
  std::uint64_t revision{};
};
[[nodiscard]] std::string serialize_sequence(const RenderedShot&, const std::string& directory,
    const std::string& prefix, const std::string& suffix);
[[nodiscard]] std::string serialize_movie(const RenderedShot&, const std::string& path,
    unsigned bit_depth, core::Av1Chroma chroma);
} // namespace vecto::otio
