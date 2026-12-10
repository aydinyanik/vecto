// Pixel conversion and the compact storage of Depth (AI) frames.
#include "vecto/core/depth_ai_analysis.hpp"
#include "vecto/core/half_float.hpp"
#include "vecto/core/image_intent.hpp"
#include <zstd.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <stdexcept>
#include <utility>
#include <vector>
namespace vecto::core {
namespace {
constexpr int kCompressionLevel = 3;
constexpr double kFillTolerance = 0.03;  // 16:9 and the input's 1.757:1 both fill it.
constexpr std::size_t kRangeStride = 7;
constexpr float kInverseNear = 1.F / kDepthAiNearDistance, kInverseFar = 1.F / kDepthAiFarDistance;

struct FrameHeader final {
  std::uint32_t width{}, height{};
  float minimum{}, maximum{};  // quantization range
  float low{}, high{};         // 1st and 99th percentile
};

const std::array<std::uint8_t, 4097>& srgb_table() {
  static const auto table = [] {
    std::array<std::uint8_t, 4097> result{};
    for (std::size_t i = 0; i < result.size(); ++i) {
      const double linear = double(i) / 4096.0;
      const double encoded = linear <= 0.0031308 ? 12.92 * linear : 1.055 * std::pow(linear, 1.0 / 2.4) - 0.055;
      result[i] = std::uint8_t(std::lround(std::clamp(encoded, 0.0, 1.0) * 255.0));
    }
    return result;
  }();
  return table;
}

std::uint8_t encode_srgb(float linear) noexcept {
  if (!(linear > 0.F)) return 0;
  const auto index = std::size_t(std::min(linear, 1.F) * 4096.F + 0.5F);
  return srgb_table()[index];
}

// Horizontal differences, split into low and high byte planes: depth is smooth, so the
// high plane is almost all zero and compresses to very little.
std::vector<std::uint8_t> split_differences(const std::vector<std::uint16_t>& values, std::uint32_t width) {
  std::vector<std::uint8_t> planes(values.size() * 2);
  for (std::size_t i = 0; i < values.size(); ++i) {
    const std::uint16_t previous = i % width == 0 ? (i >= width ? values[i - width] : std::uint16_t{0}) : values[i - 1];
    const auto difference = std::uint16_t(values[i] - previous);
    planes[i] = std::uint8_t(difference & 0xFF);
    planes[values.size() + i] = std::uint8_t(difference >> 8);
  }
  return planes;
}

std::vector<std::uint16_t> join_differences(const std::vector<std::uint8_t>& planes, std::uint32_t width) {
  const auto count = planes.size() / 2;
  std::vector<std::uint16_t> values(count);
  for (std::size_t i = 0; i < count; ++i) {
    const std::uint16_t previous = i % width == 0 ? (i >= width ? values[i - width] : std::uint16_t{0}) : values[i - 1];
    const auto difference = std::uint16_t(planes[i] | (std::uint16_t(planes[count + i]) << 8));
    values[i] = std::uint16_t(previous + difference);
  }
  return values;
}
} // namespace

DepthAiContentRect depth_ai_content_rect(std::uint32_t source_width, std::uint32_t source_height) noexcept {
  DepthAiContentRect rect;
  if (!source_width || !source_height) return rect;
  const double input_aspect = double(kDepthAiInputWidth) / double(kDepthAiInputHeight);
  const double aspect = double(source_width) / double(source_height);
  if (std::abs(aspect / input_aspect - 1.0) <= kFillTolerance) return rect;
  if (aspect > input_aspect) {
    rect.height = std::clamp<std::size_t>(std::size_t(std::lround(double(kDepthAiInputWidth) / aspect)), 1, kDepthAiInputHeight);
    rect.y = (kDepthAiInputHeight - rect.height) / 2;
  } else {
    rect.width = std::clamp<std::size_t>(std::size_t(std::lround(double(kDepthAiInputHeight) * aspect)), 1, kDepthAiInputWidth);
    rect.x = (kDepthAiInputWidth - rect.width) / 2;
  }
  return rect;
}

void depth_ai_input_frame(const ImagePixels& pixels, std::span<std::uint8_t> rgb) {
  if (rgb.size() != kDepthAiInputWidth * kDepthAiInputHeight * 3) throw std::invalid_argument("Depth input size");
  if (!pixels.width || !pixels.height || pixels.half_rgba.size() < std::size_t(pixels.width) * pixels.height)
    throw std::invalid_argument("Depth source has no readable pixels");
  const auto rect = depth_ai_content_rect(pixels.width, pixels.height);
  const auto span_of = [](std::size_t index, std::size_t target, std::size_t source) {
    const auto first = index * source / target;
    const auto last = std::max(first + 1, (index + 1) * source / target);
    return std::pair{first, std::min(last, source)};
  };
  for (std::size_t y = 0; y < rect.height; ++y) {
    const auto [top, bottom] = span_of(y, rect.height, pixels.height);
    auto* out = rgb.data() + ((rect.y + y) * kDepthAiInputWidth + rect.x) * 3;
    for (std::size_t x = 0; x < rect.width; ++x) {
      const auto [left, right] = span_of(x, rect.width, pixels.width);
      std::array<float, 3> sum{};
      for (auto sy = top; sy < bottom; ++sy) {
        const auto* row = pixels.half_rgba.data() + sy * pixels.width;
        for (auto sx = left; sx < right; ++sx) {
          for (std::size_t channel = 0; channel < 3; ++channel) sum[channel] += half_to_float(row[sx][channel]);
        }
      }
      const float weight = 1.F / float((bottom - top) * (right - left));
      for (std::size_t channel = 0; channel < 3; ++channel) *out++ = encode_srgb(sum[channel] * weight);
    }
  }
  // Repeat the content's edge across the bars.
  const auto at = [&](std::size_t x, std::size_t y) { return rgb.data() + (y * kDepthAiInputWidth + x) * 3; };
  for (std::size_t y = rect.y; y < rect.y + rect.height; ++y) {
    for (std::size_t x = 0; x < rect.x; ++x) std::memcpy(at(x, y), at(rect.x, y), 3);
    for (std::size_t x = rect.x + rect.width; x < kDepthAiInputWidth; ++x) std::memcpy(at(x, y), at(rect.x + rect.width - 1, y), 3);
  }
  for (std::size_t y = 0; y < rect.y; ++y) std::memcpy(at(0, y), at(0, rect.y), kDepthAiInputWidth * 3);
  for (std::size_t y = rect.y + rect.height; y < kDepthAiInputHeight; ++y) {
    std::memcpy(at(0, y), at(0, rect.y + rect.height - 1), kDepthAiInputWidth * 3);
  }
}

std::string encode_depth_ai_frame(std::span<const float> depth, const DepthAiContentRect& rect) {
  if (depth.size() != kDepthAiInputWidth * kDepthAiInputHeight) throw std::invalid_argument("Depth frame size");
  std::vector<float> content;
  content.reserve(rect.width * rect.height);
  for (std::size_t y = 0; y < rect.height; ++y) {
    const auto* row = depth.data() + (rect.y + y) * kDepthAiInputWidth + rect.x;
    for (std::size_t x = 0; x < rect.width; ++x) content.push_back(std::isfinite(row[x]) ? row[x] : 0.F);
  }
  FrameHeader header;
  header.width = std::uint32_t(rect.width);
  header.height = std::uint32_t(rect.height);
  const auto [minimum, maximum] = std::ranges::minmax_element(content);
  header.minimum = *minimum;
  header.maximum = *maximum;

  std::vector<float> sampled;
  sampled.reserve(content.size() / kRangeStride + 1);
  for (std::size_t i = 0; i < content.size(); i += kRangeStride) sampled.push_back(content[i]);
  const auto percentile = [&](double fraction) {
    const auto position = sampled.begin() + std::ptrdiff_t(double(sampled.size() - 1) * fraction);
    std::nth_element(sampled.begin(), position, sampled.end());
    return *position;
  };
  header.low = percentile(0.01);
  header.high = percentile(0.99);

  const float scale = header.maximum > header.minimum ? 65535.F / (header.maximum - header.minimum) : 0.F;
  std::vector<std::uint16_t> quantized(content.size());
  for (std::size_t i = 0; i < content.size(); ++i) {
    quantized[i] = std::uint16_t(std::lround((content[i] - header.minimum) * scale));
  }
  const auto planes = split_differences(quantized, header.width);
  std::string encoded(sizeof(FrameHeader) + ZSTD_compressBound(planes.size()), '\0');
  std::memcpy(encoded.data(), &header, sizeof(FrameHeader));
  const auto written = ZSTD_compress(encoded.data() + sizeof(FrameHeader), encoded.size() - sizeof(FrameHeader), planes.data(),
                                     planes.size(), kCompressionLevel);
  if (ZSTD_isError(written)) throw std::runtime_error("Cannot compress the depth frame");
  encoded.resize(sizeof(FrameHeader) + written);
  return encoded;
}

DepthAiFrameRange depth_ai_frame_range(std::string_view encoded) {
  if (encoded.size() < sizeof(FrameHeader)) throw std::runtime_error("Invalid depth frame");
  FrameHeader header;
  std::memcpy(&header, encoded.data(), sizeof(FrameHeader));
  return {header.low, header.high};
}

std::shared_ptr<const ImagePixels> decode_depth_ai_frame(std::string_view encoded, float low, float high, DepthAiValues values) {
  if (encoded.size() < sizeof(FrameHeader)) throw std::runtime_error("Invalid depth frame");
  FrameHeader header;
  std::memcpy(&header, encoded.data(), sizeof(FrameHeader));
  if (!header.width || !header.height || header.width > kDepthAiInputWidth || header.height > kDepthAiInputHeight)
    throw std::runtime_error("Invalid depth frame");
  const auto count = std::size_t(header.width) * header.height;
  std::vector<std::uint8_t> planes(count * 2);
  const auto read = ZSTD_decompress(planes.data(), planes.size(), encoded.data() + sizeof(FrameHeader), encoded.size() - sizeof(FrameHeader));
  if (ZSTD_isError(read) || read != planes.size()) throw std::runtime_error("Invalid depth frame");
  const auto quantized = join_differences(planes, header.width);

  auto pixels = std::make_shared<ImagePixels>();
  pixels->width = header.width;
  pixels->height = header.height;
  pixels->half_rgba.resize(count);
  const float step = (header.maximum - header.minimum) / 65535.F;
  const float scale = high > low ? 1.F / (high - low) : 0.F;
  const auto opaque = float_to_half(1.F);
  for (std::size_t i = 0; i < count; ++i) {
    const float depth = header.minimum + float(quantized[i]) * step;
    const float relative = std::max((depth - low) * scale, 0.F);
    // Depth estimates are inverse distance, so distance is interpolated as its inverse.
    const float output = values == DepthAiValues::relative ? relative
        : 1.F / (kInverseFar + std::min(relative, 1.F) * (kInverseNear - kInverseFar));
    const auto value = float_to_half(output);
    pixels->half_rgba[i] = {value, value, value, opaque};
  }
  return pixels;
}
} // namespace vecto::core
