#pragma once

#include "vecto/image_io/psd_layers.hpp"
#include "byte_source.hpp"

#include <cstdint>
#include <span>
#include <vector>

namespace vecto::image_io::detail {

// Where one layer channel's stored data starts: its compression word.
struct PsdChannel final {
  std::int16_t id{};
  std::uint64_t offset{}, length{};
};
struct PsdRecord final {
  PsdLayer layer;
  std::vector<PsdChannel> channels;
};
// Structure of a Photoshop document; pixel data stays in the source.
struct PsdFile final {
  bool psb{};
  std::uint16_t channels{}, depth{}, mode{};
  std::uint32_t width{}, height{};
  std::vector<std::uint8_t> icc;  // Image resource 1039; empty when untagged.
  std::vector<PsdRecord> records;     // File order; record i is subimage i + 1.
  bool merged_alpha{};                // The composite's first extra channel is its transparency.
  std::uint64_t image_data{};         // Composite compression word.
};

// Throws on a malformed or non-Photoshop source.
[[nodiscard]] PsdFile parse_psd(const ByteSource& source);

}  // namespace vecto::image_io::detail
