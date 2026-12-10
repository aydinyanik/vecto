#pragma once

#include "vecto/image_io/image_io.hpp"

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <span>
#include <stop_token>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace vecto::image_io {

// Render passes (AOVs) stored in an OpenEXR file. Each part is split by channel-name
// prefix: `diffuse.R`, `diffuse.G` and `diffuse.B` form the pass `diffuse`, and a
// part's unprefixed channels form the pass named after the part, or `RGBA` when the
// part has no name. A name used twice is qualified with its part's name or index.
struct ExrPass final {
  std::string name;
  std::uint32_t part{};
  std::string prefix;                 // Channel prefix without its trailing dot.
  std::vector<std::string> channels;  // Channel suffixes in file order (R, G, B, A, Z, …).
  std::uint32_t width{}, height{};    // The part's display window.
  // A Cryptomatte layer (ID mattes): its rank channel sets fold into this one pass, whose
  // channels read "00.R", "00.G", …; decode it with decode_exr_cryptomatte().
  bool cryptomatte{};
};

// The component a channel suffix stores: 'r', 'g', 'b', 'a', 'x', 'y' or 'z', or 0.
// Letters match either case; Redshift's red, green, blue and alpha are accepted.
[[nodiscard]] constexpr char exr_channel_component(std::string_view suffix) noexcept {
  const auto lower = [](char c) { return c >= 'A' && c <= 'Z' ? char(c - 'A' + 'a') : c; };
  if (suffix.size() == 1) {
    const char c = lower(suffix[0]);
    return std::string_view("rgbaxyz").find(c) != std::string_view::npos ? c : char{};
  }
  constexpr std::pair<std::string_view, char> words[]{{"red", 'r'}, {"green", 'g'}, {"blue", 'b'}, {"alpha", 'a'}};
  for (const auto& [word, component] : words)
    if (suffix.size() == word.size() && std::ranges::equal(suffix, word, {}, lower)) return component;
  return {};
}

// Reads the headers only. Throws on a malformed source and refuses deep and
// multi-view (stereo) files with a named reason.
[[nodiscard]] std::vector<ExrPass> read_exr_passes(std::span<const std::uint8_t> bytes);
// Reads the file at `path` where it lies, chunk by chunk (no copy in memory, no size limit).
[[nodiscard]] std::vector<ExrPass> read_exr_passes(const std::filesystem::path& path);

// Decodes the named passes with one reader open and one read of each part's needed
// channels, in the order requested. RGB and XYZ channel sets map to RGB; one or two
// other channels expand to RGB. Passes without an A channel are opaque; with one,
// `alpha` interprets it as decode() does. Color follows decode(): EXR needs an
// explicit input space, otherwise each result is unresolved with a warning. Each
// request names a pass and its alpha interpretation.
struct ExrPassRequest final {
  std::string name;
  InputAlpha alpha{InputAlpha::automatic};
};
[[nodiscard]] std::vector<DecodedImage> decode_exr_passes(std::span<const std::uint8_t> bytes,
    std::span<const ExrPassRequest> requests, InputSpace input = InputSpace::automatic, Limits limits = {},
    std::stop_token stop = {}, PixelStorage storage = PixelStorage::float32);
// Every pass with the same alpha interpretation.
[[nodiscard]] std::vector<DecodedImage> decode_exr_passes(const std::filesystem::path& path,
    std::span<const ExrPassRequest> requests, InputSpace input = InputSpace::automatic, Limits limits = {},
    std::stop_token stop = {}, PixelStorage storage = PixelStorage::float32);
[[nodiscard]] std::vector<DecodedImage> decode_exr_passes(std::span<const std::uint8_t> bytes,
    std::span<const std::string> names, InputSpace input = InputSpace::automatic, Limits limits = {},
    std::stop_token stop = {}, PixelStorage storage = PixelStorage::float32,
    InputAlpha alpha = InputAlpha::automatic);

// Reader opens by read_exr_passes and decode_exr_passes in this process (diagnostics).
[[nodiscard]] std::uint64_t exr_pass_reader_opens() noexcept;

}  // namespace vecto::image_io
