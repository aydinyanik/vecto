#pragma once

#include <filesystem>
#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace vecto::image_io {

// Photoshop folder markers. In file order a folder's group_end divider precedes
// its contents, and the group_open/closed record that names it follows them.
enum class PsdSection : std::uint8_t { layer, group_open, group_closed, group_end };

// One PSD/PSB layer record in file order (bottom to top). decode() reads record
// i as subimage i + 1; subimage 0 is the flattened composite.
struct PsdLayer final {
  std::uint32_t subimage{};
  std::string name;  // UTF-8; the Unicode name when the file stores one.
  std::int32_t left{}, top{};
  std::uint32_t width{}, height{};
  std::array<char, 4> blend{'n', 'o', 'r', 'm'};  // Blend key; folders use their section key.
  std::uint8_t opacity{255}, fill_opacity{255};
  PsdSection section{PsdSection::layer};
  bool hidden{}, clipped{}, masked{}, effects{}, adjustment{};
  bool color_channels{};  // Every color channel of the document mode is stored.
};

struct PsdDocument final {
  std::uint32_t width{}, height{};
  // Photoshop color mode: 0 bitmap, 1 grayscale, 2 indexed, 3 RGB, 4 CMYK.
  std::uint16_t color_mode{};
  std::vector<PsdLayer> layers;
};

// Reads the header and layer records only; pixels are decoded per subimage.
// Throws on a malformed or non-Photoshop source.
[[nodiscard]] PsdDocument read_psd_layers(std::span<const std::uint8_t> bytes);
// The same, read from the file where it lies (a large document is not loaded).
[[nodiscard]] PsdDocument read_psd_layers(const std::filesystem::path& path);

}  // namespace vecto::image_io
