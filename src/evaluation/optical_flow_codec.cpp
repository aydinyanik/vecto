#include "optical_flow_codec.hpp"
#include <zstd.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <stdexcept>
namespace vecto::core {
namespace {
constexpr float kMotionScale = 32; // fixed-point steps per grid cell
constexpr std::uint32_t kGridMagic = 0x33464f56;  // "VOF3"
constexpr std::uint32_t kFieldMagic = 0x46464f56; // "VOFF"
constexpr std::size_t kMaxCells = std::size_t(4096) * 4096;
std::int16_t quantize_motion(float value) {
  const auto scaled = std::round(double(value) * kMotionScale);
  return std::int16_t(std::clamp(scaled, double(std::numeric_limits<std::int16_t>::min()),
      double(std::numeric_limits<std::int16_t>::max())));
}
// LOCO-I median edge detector over already-coded neighbors.
template <class T> int predict(const T* plane, std::uint32_t width, std::uint32_t x, std::uint32_t y, std::size_t stride) {
  const auto at = [&](std::uint32_t cx, std::uint32_t cy) { return int(plane[(std::size_t(cy) * width + cx) * stride]); };
  if (y == 0) return x == 0 ? 0 : at(x - 1, 0);
  if (x == 0) return at(0, y - 1);
  const int a = at(x - 1, y), b = at(x, y - 1), c = at(x - 1, y - 1);
  if (c >= std::max(a, b)) return std::min(a, b);
  if (c <= std::min(a, b)) return std::max(a, b);
  return a + b - c;
}
std::uint16_t zigzag(int value) { return std::uint16_t((std::uint32_t(value) << 1) ^ std::uint32_t(value >> 31)); }
int unzigzag(std::uint16_t value) { return int(value >> 1) ^ -int(value & 1); }
template <class T> void put(std::string& out, const T& value) { out.append(reinterpret_cast<const char*>(&value), sizeof(T)); }
template <class T> T take(std::string_view& in) {
  if (in.size() < sizeof(T)) throw std::runtime_error("Truncated optical flow grid");
  T value; std::memcpy(&value, in.data(), sizeof(T)); in.remove_prefix(sizeof(T));
  return value;
}
// Two-channel fields take four byte planes, confidences one plane of 4-bit residuals.
void encode_vector(std::string& raw, const std::vector<float>& values, std::uint32_t width, std::uint32_t height) {
  const auto cells = std::size_t(width) * height;
  std::vector<std::int16_t> fixed(cells * 2);
  for (std::size_t i = 0; i < fixed.size(); ++i) fixed[i] = quantize_motion(values[i]);
  const auto offset = raw.size();
  raw.resize(offset + cells * 4);
  for (std::uint32_t y = 0; y < height; ++y)
    for (std::uint32_t x = 0; x < width; ++x) {
      const auto i = std::size_t(y) * width + x;
      for (std::size_t c = 0; c < 2; ++c) {
        const auto residual = zigzag(std::int16_t(std::uint16_t(int(fixed[i * 2 + c]) - predict(fixed.data() + c, width, x, y, 2))));
        raw[offset + (c * 2) * cells + i] = char(residual & 0xFF);
        raw[offset + (c * 2 + 1) * cells + i] = char(residual >> 8);
      }
    }
}
std::vector<float> decode_vector(std::string_view& raw, std::uint32_t width, std::uint32_t height) {
  const auto cells = std::size_t(width) * height;
  if (raw.size() < cells * 4) throw std::runtime_error("Truncated optical flow planes");
  std::vector<std::int16_t> fixed(cells * 2);
  for (std::uint32_t y = 0; y < height; ++y)
    for (std::uint32_t x = 0; x < width; ++x) {
      const auto i = std::size_t(y) * width + x;
      for (std::size_t c = 0; c < 2; ++c) {
        const auto residual = std::uint16_t(std::uint8_t(raw[(c * 2) * cells + i]) | (std::uint8_t(raw[(c * 2 + 1) * cells + i]) << 8));
        fixed[i * 2 + c] = std::int16_t(std::uint16_t(unzigzag(residual) + predict(fixed.data() + c, width, x, y, 2)));
      }
    }
  raw.remove_prefix(cells * 4);
  std::vector<float> values(cells * 2);
  for (std::size_t i = 0; i < values.size(); ++i) values[i] = float(fixed[i]) / kMotionScale;
  return values;
}
void encode_confidence(std::string& raw, const std::vector<std::uint8_t>& values, std::uint32_t width, std::uint32_t height) {
  const auto cells = std::size_t(width) * height;
  std::vector<std::uint8_t> nibbles(cells);
  for (std::size_t i = 0; i < cells; ++i) nibbles[i] = std::uint8_t(values[i] >> 4);
  const auto offset = raw.size();
  raw.resize(offset + cells);
  for (std::uint32_t y = 0; y < height; ++y)
    for (std::uint32_t x = 0; x < width; ++x) {
      const auto i = std::size_t(y) * width + x;
      raw[offset + i] = char((nibbles[i] - predict(nibbles.data(), width, x, y, 1)) & 0xFF);
    }
}
std::vector<std::uint8_t> decode_confidence(std::string_view& raw, std::uint32_t width, std::uint32_t height) {
  const auto cells = std::size_t(width) * height;
  if (raw.size() < cells) throw std::runtime_error("Truncated optical flow planes");
  std::vector<std::uint8_t> nibbles(cells);
  for (std::uint32_t y = 0; y < height; ++y)
    for (std::uint32_t x = 0; x < width; ++x) {
      const auto i = std::size_t(y) * width + x;
      nibbles[i] = std::uint8_t((std::uint8_t(raw[i]) + predict(nibbles.data(), width, x, y, 1)) & 0x0F);
    }
  raw.remove_prefix(cells);
  for (auto& value : nibbles) value = std::uint8_t(value * 17);
  return nibbles;
}
void compress_into(std::string& out, const std::string& raw) {
  const auto header = out.size();
  out.resize(header + ZSTD_compressBound(raw.size()));
  thread_local const std::unique_ptr<ZSTD_CCtx, decltype(&ZSTD_freeCCtx)> context(ZSTD_createCCtx(), &ZSTD_freeCCtx);
  if (!context) throw std::bad_alloc();
  const auto size = ZSTD_compressCCtx(context.get(), out.data() + header, out.size() - header, raw.data(), raw.size(), 3);
  if (ZSTD_isError(size)) throw std::runtime_error(ZSTD_getErrorName(size));
  out.resize(header + size); out.shrink_to_fit();
}
std::string decompress(std::string_view in, std::size_t size) {
  std::string raw(size, '\0');
  thread_local const std::unique_ptr<ZSTD_DCtx, decltype(&ZSTD_freeDCtx)> context(ZSTD_createDCtx(), &ZSTD_freeDCtx);
  if (!context) throw std::bad_alloc();
  const auto actual = ZSTD_decompressDCtx(context.get(), raw.data(), raw.size(), in.data(), in.size());
  if (ZSTD_isError(actual) || actual != size) throw std::runtime_error("Invalid compressed optical flow grid");
  return raw;
}
void check_size(std::uint32_t width, std::uint32_t height) {
  const auto cells = std::size_t(width) * height;
  if (cells == 0 || cells > kMaxCells) throw std::runtime_error("Invalid optical flow grid size");
}
std::uint8_t quantize_confidence(std::uint8_t value) { return std::uint8_t((value >> 4) * 17); }
} // namespace
void quantize_optical_flow_grid(OpticalFlowGrid& grid) {
  for (auto* field : {&grid.motion, &grid.forward, &grid.inverse})
    for (auto& value : *field) value = float(quantize_motion(value)) / kMotionScale;
  for (auto* field : {&grid.confidence, &grid.forward_confidence, &grid.inverse_confidence})
    for (auto& value : *field) value = quantize_confidence(value);
}
void quantize_optical_flow_field(std::vector<float>& values) {
  for (auto& value : values) value = float(quantize_motion(value)) / kMotionScale;
}
std::string encode_optical_flow_grid(const OpticalFlowGrid& grid) {
  const auto cells = std::size_t(grid.width) * grid.height;
  check_size(grid.width, grid.height);
  const bool accumulated = grid.has_accumulated();
  if (grid.motion.size() != cells * 2 || grid.confidence.size() != cells ||
      (accumulated && (grid.forward.size() != cells * 2 || grid.inverse.size() != cells * 2 ||
       grid.forward_confidence.size() != cells || grid.inverse_confidence.size() != cells)))
    throw std::invalid_argument("Malformed optical flow grid");
  std::string out;
  put(out, kGridMagic); put(out, grid.width); put(out, grid.height);
  for (const auto value : grid.translation) put(out, value);
  for (const auto value : grid.similarity) put(out, value);
  put(out, grid.source_frame_seconds);
  put(out, std::uint8_t(grid.cut));
  put(out, std::uint8_t(accumulated));
  if (accumulated) {
    for (const auto value : grid.accumulated_translation) put(out, value);
    for (const auto value : grid.accumulated_similarity) put(out, value);
  }
  // Sections: compressed size, then the zstd frame of one part's planes.
  const auto section = [&](const std::vector<float>& vectors, const std::vector<std::uint8_t>& confidence) {
    std::string raw;
    raw.reserve(cells * 5);
    encode_vector(raw, vectors, grid.width, grid.height);
    encode_confidence(raw, confidence, grid.width, grid.height);
    std::string compressed;
    compress_into(compressed, raw);
    put(out, std::uint32_t(compressed.size()));
    out += compressed;
  };
  section(grid.motion, grid.confidence);
  if (accumulated) { section(grid.forward, grid.forward_confidence); section(grid.inverse, grid.inverse_confidence); }
  return out;
}
std::shared_ptr<const OpticalFlowGrid> decode_optical_flow_grid(std::string_view in, std::uint8_t parts) {
  if (take<std::uint32_t>(in) != kGridMagic) throw std::runtime_error("Invalid optical flow grid");
  auto grid = std::make_shared<OpticalFlowGrid>();
  grid->width = take<std::uint32_t>(in); grid->height = take<std::uint32_t>(in);
  check_size(grid->width, grid->height);
  for (auto& value : grid->translation) value = take<float>(in);
  for (auto& value : grid->similarity) value = take<float>(in);
  grid->source_frame_seconds = take<double>(in);
  grid->cut = take<std::uint8_t>(in) != 0;
  grid->accumulated = take<std::uint8_t>(in) != 0;
  if (grid->accumulated) {
    for (auto& value : grid->accumulated_translation) value = take<float>(in);
    for (auto& value : grid->accumulated_similarity) value = take<float>(in);
  }
  const auto cells = std::size_t(grid->width) * grid->height;
  const auto section = [&](bool wanted, std::vector<float>& vectors, std::vector<std::uint8_t>& confidence) {
    const auto size = take<std::uint32_t>(in);
    if (in.size() < size) throw std::runtime_error("Truncated optical flow grid");
    if (wanted) {
      const auto storage = decompress(in.substr(0, size), cells * 5);
      std::string_view raw = storage;
      vectors = decode_vector(raw, grid->width, grid->height);
      confidence = decode_confidence(raw, grid->width, grid->height);
    }
    in.remove_prefix(size);
  };
  section(parts & kOpticalFlowMotion, grid->motion, grid->confidence);
  if (grid->accumulated) {
    section(parts & kOpticalFlowForward, grid->forward, grid->forward_confidence);
    section(parts & kOpticalFlowInverse, grid->inverse, grid->inverse_confidence);
  }
  return grid;
}
std::string encode_optical_flow_field(std::uint32_t width, std::uint32_t height, const std::vector<float>& values) {
  check_size(width, height);
  if (values.size() != std::size_t(width) * height * 2) throw std::invalid_argument("Malformed optical flow field");
  std::string raw;
  encode_vector(raw, values, width, height);
  std::string out;
  put(out, kFieldMagic); put(out, width); put(out, height);
  compress_into(out, raw);
  return out;
}
std::vector<float> decode_optical_flow_field(std::string_view in, std::uint32_t& width, std::uint32_t& height) {
  if (take<std::uint32_t>(in) != kFieldMagic) throw std::runtime_error("Invalid optical flow field");
  width = take<std::uint32_t>(in); height = take<std::uint32_t>(in);
  check_size(width, height);
  const auto storage = decompress(in, std::size_t(width) * height * 4);
  std::string_view raw = storage;
  return decode_vector(raw, width, height);
}
} // namespace vecto::core
