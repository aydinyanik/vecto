// A host video frame's picture reduced for analysis (core::ReducedColorCarrier).
#include "video_host_frame.hpp"

#include "dense_cloud_frames.hpp"
#include "vecto/core/work_pool.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace vecto::application {
namespace {
// A weighted average of one channel of a video plane over an analysis pixel's taps, on the 8-bit scale.
float plane_average(const VideoHostPlane& plane, std::size_t sample, std::size_t channel,
    const core::AreaTaps& column, const core::AreaTaps& row) {
  float sum{};
  for (std::size_t r = 0; r < row.weights.size(); ++r) {
    const auto* line = plane.bytes.data() + std::size_t(row.first + r) * plane.row_bytes;
    float along{};
    for (std::size_t c = 0; c < column.weights.size(); ++c) {
      const auto* at = line + (std::size_t(column.first + c) * plane.channels + channel) * sample;
      float value = float(*at);
      if (sample == 2) {
        // 16-bit rows hold the code MSB-aligned.
        std::uint16_t wide{};
        std::memcpy(&wide, at, 2);
        value = float(wide) / 257.f;
      }
      along += value * column.weights[c];
    }
    sum += along * row.weights[r];
  }
  return sum;
}

std::uint8_t to_byte(float value) {
  return static_cast<std::uint8_t>(std::lround(std::clamp(value, 0.f, 1.f) * 255.f));
}
}  // namespace

// The Y'CbCr planes averaged over each reduced pixel, then the matrix: the result is the frame's
// own R'G'B' code values (sRGB / BT.709 transfer), so no working-space image is made.
bool VideoHostFrame::reduced_srgb(std::uint32_t source_width, std::uint32_t source_height, std::uint32_t width,
    std::uint32_t height, std::vector<std::uint8_t>& rgb) const {
  const bool planar = plane_count == 3;
  const bool interleaved = plane_count == 2;
  if (color.hdr() || color.bit_depth < 8 || !(planar || interleaved)) return false;
  const auto& luma = planes[0];
  const auto& blue = planes[1];
  const auto& red = planar ? planes[2] : planes[1];
  const std::size_t red_channel = planar ? 0 : 1;
  const bool usable = luma.width == source_width && luma.height == source_height && luma.channels == 1 &&
      blue.width && blue.height && red.width == blue.width && red.height == blue.height &&
      blue.channels == (planar ? 1u : 2u) && red.channels == blue.channels;
  if (!usable) return false;

  rgb.resize(std::size_t(width) * height * 3);
  const std::size_t sample = color.bit_depth > 8 ? 2 : 1;
  const auto luma_columns = core::area_taps(luma.width, width);
  const auto luma_rows = core::area_taps(luma.height, height);
  const auto chroma_columns = core::area_taps(blue.width, width);
  const auto chroma_rows = core::area_taps(blue.height, height);
  const float luma_black = color.full_range ? 0.f : 16.f;
  const float luma_range = color.full_range ? 255.f : 219.f;
  const float chroma_range = color.full_range ? 255.f : 224.f;
  const float kr = color.kr, kb = color.kb, kg = 1.f - color.kr - color.kb;
  core::parallel_work(height, std::size_t(luma.width) * luma.height, [&](std::size_t y) {
    for (std::uint32_t x = 0; x < width; ++x) {
      const float brightness = (plane_average(luma, sample, 0, luma_columns[x], luma_rows[y]) - luma_black) / luma_range;
      const float cb = (plane_average(blue, sample, 0, chroma_columns[x], chroma_rows[y]) - 128.f) / chroma_range;
      const float cr = (plane_average(red, sample, red_channel, chroma_columns[x], chroma_rows[y]) - 128.f) / chroma_range;
      const float r = brightness + 2.f * (1.f - kr) * cr;
      const float b = brightness + 2.f * (1.f - kb) * cb;
      const float g = (brightness - kr * r - kb * b) / kg;
      const std::size_t pixel = (y * width + x) * 3;
      rgb[pixel] = to_byte(r);
      rgb[pixel + 1] = to_byte(g);
      rgb[pixel + 2] = to_byte(b);
    }
  });
  return true;
}
}  // namespace vecto::application
