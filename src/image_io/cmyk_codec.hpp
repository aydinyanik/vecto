#pragma once
// ICC-005 CMYK raster interchange internals. CMYK samples stay ink amounts in [0,1]
// (0 = no ink) until the one qualified vecto::color::icc CMYK transform; no codec
// converts them to RGB first.
#include "image_io_internal.hpp"
#include "vecto/color/icc.hpp"
#include "vecto/core/icc_profile_resource.hpp"

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace vecto::image_io::detail {
inline constexpr const char* kCmykRgbFormatError =
    "PNG and JPEG deliver RGB only; choose TIFF for a CMYK output profile";

// OIIO converts CMYK JPEG to RGB itself, so JPEG ink comes from libjpeg directly.
// Adobe (APP14) CMYK/YCCK JPEGs store inverted ink (0 = full ink), as Photoshop
// writes them; they are inverted back here. Returns nullopt for non-CMYK JPEGs.
struct CmykJpeg final {
  std::uint32_t width{}, height{};
  bool adobe_inverted{};
  std::vector<float> ink;  // Row-major, 4 per pixel, unoriented (as stored).
};
[[nodiscard]] std::optional<CmykJpeg> decode_cmyk_jpeg(std::span<const std::uint8_t> bytes,
                                                       const Limits& limits, std::stop_token stop);

class ByteSource;

// OIIO reports CMYK with extra samples (saved selections, spot channels, alpha) as "color
// separated", as it does multi-ink files, and does not expose the tags that tell them apart.
// Reads them from one directory of a TIFF: nullopt unless it is four CMYK inks plus samples its
// ExtraSamples tag accounts for. `transparency`: the first extra sample is an alpha channel.
struct CmykTiffExtraSamples final {
  bool transparency{};
};
[[nodiscard]] std::optional<CmykTiffExtraSamples> read_cmyk_tiff_extra_samples(const ByteSource& source,
                                                                               std::uint32_t subimage);

// Streams one baseline TIFF: PhotometricInterpretation separated, InkSet CMYK,
// 4 contiguous 8/16-bit samples, uncompressed one-row strips, ICC tag 34675. The
// directory precedes the pixels, so output is written strictly in order.
using ByteSink = std::function<void(std::span<const std::uint8_t>)>;
class CmykTiffWriter final {
 public:
  CmykTiffWriter(std::uint32_t width, std::uint32_t height, int bit_depth,
                 const core::OutputColorProfile& profile, double resolution_ppi, ByteSink sink,
                 std::stop_token stop);
  // Consecutive complete rows of premultiplied working RGBA.
  void write(std::uint32_t first, std::span<const color::Pixel> pixels);
  void close();

 private:
  std::uint32_t width_, height_, next_{};
  int bit_depth_;
  ByteSink sink_;
  std::stop_token stop_;
  std::shared_ptr<const color::icc::Transform> transform_;
  std::vector<color::Pixel> row_;
  std::vector<float> ink_;
  std::vector<std::uint8_t> bytes_;
};
}  // namespace vecto::image_io::detail
