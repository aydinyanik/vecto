// Decoder for the PlayCanvas/SuperSplat compressed `.ply` layout (gaussian-splats.md
// section 11, GS-002): per-256-splat chunk ranges, four packed 32-bit words per splat and
// optional quantised SH bytes. Written from the format description.
#include "ply_layout.hpp"
#include "splat_pack.hpp"

#include <bit>
#include <cmath>

namespace vecto::core::splat_ply {
namespace {

constexpr float kShC0 = 0.28209479177387814F;
constexpr std::size_t kSplatsPerChunk = 256;
constexpr std::size_t kBlockSplats = 16384;

std::uint32_t word_at(const std::uint8_t* record, const Property& property) {
  const auto* bytes = record + property.offset;
  return static_cast<std::uint32_t>(bytes[0]) | (static_cast<std::uint32_t>(bytes[1]) << 8) |
         (static_cast<std::uint32_t>(bytes[2]) << 16) | (static_cast<std::uint32_t>(bytes[3]) << 24);
}

float float_at(const std::uint8_t* record, const Property& property) {
  return std::bit_cast<float>(word_at(record, property));
}

float lerp(float low, float high, float t) {
  return low + t * (high - low);
}

// 11-10-11 bit unorm triple (x in the high bits).
std::array<float, 3> unpack_111011(std::uint32_t value) {
  return {static_cast<float>((value >> 21) & 2047U) / 2047.0F, static_cast<float>((value >> 11) & 1023U) / 1023.0F,
          static_cast<float>(value & 2047U) / 2047.0F};
}

// Largest-component index in bits 31..30 over rot_0..rot_3 (w, x, y, z); the other three
// follow in ascending order, each a 10-bit unorm of value * sqrt(1/2) + 0.5.
std::array<float, 4> unpack_rotation(std::uint32_t value) {
  constexpr float kNorm = 1.41421356237F;
  const std::array<float, 3> small{(static_cast<float>((value >> 20) & 1023U) / 1023.0F - 0.5F) * kNorm,
                                   (static_cast<float>((value >> 10) & 1023U) / 1023.0F - 0.5F) * kNorm,
                                   (static_cast<float>(value & 1023U) / 1023.0F - 0.5F) * kNorm};
  const float largest =
      std::sqrt(std::max(0.0F, 1.0F - (small[0] * small[0] + small[1] * small[1] + small[2] * small[2])));
  const auto index = static_cast<std::size_t>(value >> 30);
  std::array<float, 4> rotation{};
  std::size_t next = 0;
  for (std::size_t i = 0; i < 4; ++i) rotation[i] = i == index ? largest : small[next++];
  return rotation;
}

}  // namespace

void decode_compressed(splat_stream::ByteStream& stream, const Layout& layout, GaussianSplatSource& out,
                       const std::function<void(float)>& progress) {
  const auto& packed = layout.packed;
  stream.skip(layout.skip_bytes);
  std::vector<std::uint8_t> chunks(packed.chunks * packed.chunk_stride);
  stream.read(chunks.data(), chunks.size());

  const std::size_t count = layout.count;
  const std::size_t total = count * (packed.sh_stride > 0 ? 2 : 1);
  std::size_t next_report = 0;
  splat_pack::Bounds bounds(count);
  std::vector<std::uint8_t> block(kBlockSplats * std::max(layout.stride, packed.sh_stride));
  for (std::size_t first = 0; first < count; first += kBlockSplats) {
    const std::size_t n = std::min(kBlockSplats, count - first);
    stream.read(block.data(), n * layout.stride);
    for (std::size_t j = 0; j < n; ++j) {
      const std::size_t index = first + j;
      const auto* record = block.data() + j * layout.stride;
      const auto* chunk = chunks.data() + (index / kSplatsPerChunk) * packed.chunk_stride;
      const auto range = [&](std::size_t i) { return float_at(chunk, packed.ranges[i]); };

      splat_pack::SplatValues splat;
      const auto position = unpack_111011(word_at(record, packed.packed[0]));
      const auto scale = unpack_111011(word_at(record, packed.packed[2]));
      for (std::size_t axis = 0; axis < 3; ++axis) {
        splat.centre[axis] = lerp(range(axis), range(3 + axis), position[axis]);
        splat.log_scale[axis] = lerp(range(6 + axis), range(9 + axis), scale[axis]);
      }
      splat.rotation = unpack_rotation(word_at(record, packed.packed[1]));
      const std::uint32_t colour = word_at(record, packed.packed[3]);
      for (std::size_t channel = 0; channel < 3; ++channel) {
        float value = static_cast<float>((colour >> (24 - 8 * channel)) & 255U) / 255.0F;
        if (packed.colour_ranges) {
          value = lerp(float_at(chunk, packed.colour[channel]), float_at(chunk, packed.colour[3 + channel]), value);
        }
        splat.dc[channel] = (value - 0.5F) / kShC0;
      }
      splat.opacity = static_cast<float>(colour & 255U) / 255.0F;
      splat_pack::write_base(out, index, splat);
      bounds.add(splat.centre);
    }
    splat_stream::report(progress, first + n, total, next_report);
  }
  bounds.finish(out);

  if (packed.sh_stride == 0) return;
  const std::size_t coefficients = splat_rest_coefficients(layout.degree);
  std::vector<float> rest(coefficients * 3);
  for (std::size_t first = 0; first < count; first += kBlockSplats) {
    const std::size_t n = std::min(kBlockSplats, count - first);
    stream.read(block.data(), n * packed.sh_stride);
    for (std::size_t j = 0; j < n; ++j) {
      const auto* record = block.data() + j * packed.sh_stride;
      // Channel-major in the file; byte b stands for ((b + 0.5) / 256 - 0.5) * 8.
      for (std::size_t channel = 0; channel < 3; ++channel) {
        for (std::size_t k = 0; k < coefficients; ++k) {
          const auto byte = record[packed.sh[channel * coefficients + k].offset];
          rest[k * 3 + channel] = ((static_cast<float>(byte) + 0.5F) / 256.0F - 0.5F) * 8.0F;
        }
      }
      splat_pack::write_rest(out, first + j, rest);
    }
    splat_stream::report(progress, count + first + n, total, next_report);
  }
}

}  // namespace vecto::core::splat_ply
