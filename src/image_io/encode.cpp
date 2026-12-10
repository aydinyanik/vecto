#include "vecto/image_io/image_io.hpp"
#include "output_scanlines.hpp"
#include <OpenImageIO/filesystem.h>
#include <OpenImageIO/imageio.h>
#include <algorithm>
#include <cmath>

namespace vecto::image_io {
namespace {
// IOVecOutput::write delegates to virtual pwrite. Refuse before its vector grows,
// including codecs that seek back to rewrite headers or write out of order.
class BoundedOutput final : public OIIO::Filesystem::IOVecOutput {
 public:
  explicit BoundedOutput(std::size_t limit) : limit_(limit) {}
  std::size_t pwrite(const void* data, std::size_t size, std::int64_t offset) override {
    if (offset < 0 || static_cast<std::uint64_t>(offset) > limit_ ||
        size > limit_ - static_cast<std::size_t>(offset)) {
      error("Encoded image exceeds source byte limit");
      return 0;
    }
    return IOVecOutput::pwrite(data, size, offset);
  }
 private:
  std::size_t limit_;
};
}
std::vector<std::uint8_t> encode_png(std::uint32_t width, std::uint32_t height,
    std::span<const color::Pixel> working, PngOutputOptions options, Limits limits, std::stop_token stop) {
  detail::cancelled(stop);
  detail::initialize_codec_runtime();
  const auto count=detail::pixel_count(width,height,limits);
  if(count!=working.size()) throw std::runtime_error("Export dimensions do not match pixels");
  if(options.profile.cmyk()) throw std::runtime_error(detail::kCmykRgbFormatError);
  BoundedOutput output(limits.source_bytes);
  auto writer=OIIO::ImageOutput::create("png");
  if(!writer) throw std::runtime_error("Output codec is unavailable: png");
  detail::OutputScanlines rows(*writer,width,height,"png",{},95,options.compression_level,
      ExrCompression::zip,45,false,stop,options.profile,options.bit_depth);
  rows.set_description(options.description);
  rows.open("output.png",&output); rows.write(0,working); rows.close();
  const auto& bytes=output.buffer();
  if(bytes.size()>limits.source_bytes) throw std::runtime_error("Encoded image exceeds source byte limit");
  return {bytes.begin(),bytes.end()};
}
// GAME-044: straight RGBA8 bytes as they are; unassociated alpha, so OIIO does not touch them.
std::vector<std::uint8_t> encode_png_rgba8(std::uint32_t width, std::uint32_t height,
    std::span<const std::uint8_t> rgba, std::stop_token stop) {
  detail::cancelled(stop);
  detail::initialize_codec_runtime();
  const Limits limits;
  const auto count = detail::pixel_count(width, height, limits);
  if (rgba.size() != count * 4) throw std::runtime_error("Export dimensions do not match pixels");
  OIIO::ImageSpec spec(int(width), int(height), 4, OIIO::TypeDesc::UINT8);
  spec.alpha_channel = 3;
  spec.attribute("Software", "Vecto");
  spec.attribute("oiio:ColorSpace", "srgb_rec709_scene");
  spec.attribute("oiio:UnassociatedAlpha", 1);
  spec.attribute("png:compressionLevel", 6);
  BoundedOutput output(limits.source_bytes);
  auto writer = OIIO::ImageOutput::create("png");
  if (!writer) throw std::runtime_error("Output codec is unavailable: png");
  writer->threads(1);
  if (!writer->set_ioproxy(&output) || !writer->open("output.png", spec) ||
      !writer->write_image(OIIO::TypeDesc::UINT8, rgba.data()) || !writer->close() || writer->has_error())
    throw std::runtime_error("The PNG encoder failed");
  detail::cancelled(stop);
  const auto& bytes = output.buffer();
  if (bytes.size() > limits.source_bytes) throw std::runtime_error("Encoded image exceeds source byte limit");
  return {bytes.begin(), bytes.end()};
}
std::vector<std::uint8_t> encode_sdr(SdrFormat format, std::uint32_t width, std::uint32_t height,
    std::span<const color::Pixel> working, std::optional<color::Pixel> background,
    int jpeg_quality, core::OutputColorProfile profile, Limits limits, std::stop_token stop) {
  detail::cancelled(stop);
  detail::initialize_codec_runtime();
  const auto count = detail::pixel_count(width, height, limits);
  if (count != working.size()) throw std::runtime_error("Export dimensions do not match pixels");
  const char* extension = nullptr;
  switch (format) {
    case SdrFormat::png: extension = "png"; break;
    case SdrFormat::jpeg: extension = "jpg"; break;
    case SdrFormat::tiff: extension = "tif"; break;
    case SdrFormat::targa: extension = "tga"; break;
  }
  if (!extension || jpeg_quality < 1 || jpeg_quality > 100)
    throw std::runtime_error("Invalid SDR format or JPEG quality");
  if (profile.cmyk()) throw std::runtime_error(format == SdrFormat::tiff ?
      "CMYK output profiles deliver through encode_cmyk_tiff" : detail::kCmykRgbFormatError);
  BoundedOutput output(limits.source_bytes);
  auto writer = OIIO::ImageOutput::create(extension);
  if (!writer) throw std::runtime_error("Output codec is unavailable: " + std::string(extension));
  detail::OutputScanlines rows(*writer,width,height,extension,background,jpeg_quality,6,
      ExrCompression::zip,45,false,stop,profile);
  rows.open("output."+std::string(extension),&output);
  rows.write(0,working); rows.close();
  const auto& bytes = output.buffer();
  if (bytes.size() > limits.source_bytes) throw std::runtime_error("Encoded image exceeds source byte limit");
  return {bytes.begin(), bytes.end()};
}
}  // namespace vecto::image_io
