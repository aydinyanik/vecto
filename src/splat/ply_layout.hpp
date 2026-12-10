#pragma once
// The vertex layout of a Gaussian Splat `.ply` header (gaussian-splats.md 4.1 and
// section 10 item 9).
#include "splat_stream.hpp"
#include "vecto/core/gaussian_splat_source.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string_view>
#include <vector>

namespace vecto::core::splat_ply {

enum class Format { binary_little_endian, binary_big_endian, ascii };
enum class ScalarType { int8, uint8, int16, uint16, int32, uint32, float32, float64 };

// Binary files: `offset` is the byte offset in the vertex record. ASCII files: it is
// the value's position on the vertex line.
struct Property final {
  ScalarType type{};
  std::size_t offset{};
};

// The PlayCanvas/SuperSplat compressed layout: a `chunk` element of per-256-splat ranges,
// a `vertex` element of four packed 32-bit words and an optional `sh` element of
// quantised f_rest bytes (channel-major, like the uncompressed layout).
struct CompressedLayout final {
  std::size_t chunks{};
  std::size_t chunk_stride{};
  std::size_t sh_stride{};      // 0 without an sh element.
  // min_x min_y min_z max_x max_y max_z, min_scale_x..z, max_scale_x..z.
  std::array<Property, 12> ranges{};
  bool colour_ranges{};
  std::array<Property, 6> colour{};  // min_r min_g min_b max_r max_g max_b.
  // packed_position, packed_rotation, packed_scale, packed_color.
  std::array<Property, 4> packed{};
  std::vector<Property> sh;     // f_rest_0.. in file order.
};

struct Layout final {
  Format format{};
  bool compressed{};
  std::size_t count{};
  std::size_t stride{};         // Binary: bytes per vertex record. ASCII: values per line.
  std::size_t skip_bytes{};     // Binary: fixed-size elements stored before the vertices.
  std::size_t skip_lines{};     // ASCII: lines of elements stored before the vertices.
  unsigned degree{};
  unsigned lobes{};
  bool antialiased{};
  std::array<Property, 3> centre{};
  std::array<Property, 3> scale{};
  std::array<Property, 4> rotation{};
  Property opacity{};
  std::array<Property, 3> dc{};
  // Optional `nx ny nz`. 3DGS trainers leave zeros there; Vecto's Dense Point Cloud writes the
  // measured surface normal of every point (motion-tracking.md 4.12).
  bool normals{};
  std::array<Property, 3> normal{};
  std::vector<Property> rest;   // File order: channel-major.
  std::vector<Property> lobe;   // File order: field-major (sb_params_{f * lobes + l}).
  // Compressed files: skip_bytes leads to the chunk element, which the vertex and sh
  // elements follow directly.
  CompressedLayout packed;
};

[[nodiscard]] std::size_t scalar_bytes(ScalarType) noexcept;
// Parses the header text up to and including "end_header\n". Throws GaussianSplatRefused.
[[nodiscard]] Layout parse_header(std::string_view header, const GaussianSplatLimits&);
// Decodes a compressed layout's elements from `stream`, positioned at the body start.
void decode_compressed(splat_stream::ByteStream&, const Layout&, GaussianSplatSource&,
                       const std::function<void(float)>& progress);

}  // namespace vecto::core::splat_ply
