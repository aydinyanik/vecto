#include "vecto/application/output_encoding.hpp"
#include "vecto/application/output.hpp"
#include "output_verification.hpp"
#include "preview_worker.hpp"
#include <algorithm>
#include <chrono>
#include <stdexcept>

namespace vecto::application {
namespace {
image_io::ExrCompression image_compression(core::ExrCompression value) {
  switch(value) {
    case core::ExrCompression::none: return image_io::ExrCompression::none;
    case core::ExrCompression::rle: return image_io::ExrCompression::rle;
    case core::ExrCompression::zip: return image_io::ExrCompression::zip;
    case core::ExrCompression::zips: return image_io::ExrCompression::zips;
    case core::ExrCompression::piz: return image_io::ExrCompression::piz;
    case core::ExrCompression::pxr24: return image_io::ExrCompression::pxr24;
    case core::ExrCompression::b44: return image_io::ExrCompression::b44;
    case core::ExrCompression::b44a: return image_io::ExrCompression::b44a;
    case core::ExrCompression::dwaa: return image_io::ExrCompression::dwaa;
    case core::ExrCompression::dwab: return image_io::ExrCompression::dwab;
  }
  throw std::runtime_error("Unsupported EXR compression mode");
}
}
EncodedOutput encode_output(std::uint32_t width, std::uint32_t height,
    std::vector<color::Pixel> pixels, const core::RasterExportPreset& preset,
    core::Color background, std::stop_token stop, core::OutputColorProfile profile,
    const core::ResourceBudget* budget) {
  validate_output_preset(preset,background);
  validate_output_profile(preset,profile);
  using Clock = std::chrono::steady_clock;
  const auto start = Clock::now();
  EncodedOutput result;
  image_io::Limits limits;
  if (budget) {
    if (preset.format != core::OutputFormat::png || width > kPreviewMaxEdge || height > kPreviewMaxEdge)
      throw core::ResourceLimit("bounded PNG encoding requires dimensions at most 4096");
    // Stored (uncompressed) PNG worst case: filtered rows plus deflate block/chunk overhead.
    const auto rows = (std::size_t(width) * 4 * preset.bit_depth / 8 + 1) * height;
    limits.source_bytes = std::min(kPreviewPngLimit, rows + rows / 64 + 64U * 1024);
    // The image-I/O adapter admits two image buffers plus three conversion rows.
    limits.working_bytes = (std::size_t(width) * height * 2 + std::size_t(width) * 3) * sizeof(color::Pixel);
    limits.dimension = kPreviewMaxEdge;
    // Verification pixels, up to three compressed-buffer extents during growth/
    // delivery, row conversion and codec workspace. Input staging retains its
    // caller-owned lease until this call returns (a conservative overlap).
    result.memory = budget->reserve(limits.working_bytes + 3 * limits.source_bytes +
        std::size_t(width) * 64 + 1024U * 1024, "PNG encoding and verification");
  }
  switch (preset.format) {
    case core::OutputFormat::png:
      result.bytes = image_io::encode_png(width,height,pixels,
          {static_cast<int>(preset.png_compression_level),static_cast<int>(preset.bit_depth),profile},limits,stop); break;
    case core::OutputFormat::jpeg: {
      const auto matte = core::color_in_space(background,core::ColorSpace::linear_srgb);
      result.bytes = image_io::encode_sdr(image_io::SdrFormat::jpeg,width,height,pixels,
          color::Pixel{static_cast<float>(matte.red),static_cast<float>(matte.green),static_cast<float>(matte.blue),1},
          static_cast<int>(preset.jpeg_quality),profile,{},stop);
      break;
    }
    case core::OutputFormat::tiff:
      result.bytes = profile.cmyk() ?
          image_io::encode_cmyk_tiff(width,height,pixels,profile,int(preset.bit_depth),96.,{},stop) :
          image_io::encode_sdr(image_io::SdrFormat::tiff,width,height,pixels,{},95,profile,{},stop);
      break;
    case core::OutputFormat::exr:
      result.bytes = image_io::encode_exr(width,height,pixels,{preset.exr_full_float,
          image_compression(preset.exr_compression),static_cast<float>(preset.exr_dwa_compression_level)},{},stop); break;
    default: throw std::runtime_error("Unsupported output format");
  }
  std::vector<color::Pixel>().swap(pixels);
  const auto encoded = Clock::now();
  const bool exr = preset.format == core::OutputFormat::exr;
  result.verified = image_io::decode(result.bytes,exr ? image_io::InputSpace::assign_linear_srgb : image_io::InputSpace::automatic,
      limits,stop,exr ? "output.exr" : preset.format == core::OutputFormat::jpeg ? "output.jpg" :
      preset.format == core::OutputFormat::tiff ? "output.tif" : "output.png");
  const auto& metadata = result.verified.metadata;
  if (metadata.width != width || metadata.height != height || result.verified.pixels.empty() ||
      metadata.channels != (preset.format == core::OutputFormat::jpeg ? 3 : 4))
    throw std::runtime_error("Encoded output failed dimensions/channels validation");
  const auto expected = profile.cmyk() ? image_io::Interpretation::tagged_cmyk :
      profile.custom() ? image_io::Interpretation::tagged_icc :
      profile == core::ColorProfile::adobe_rgb ? image_io::Interpretation::tagged_adobe_rgb :
      profile == core::ColorProfile::display_p3 ? image_io::Interpretation::tagged_display_p3 :
      image_io::Interpretation::tagged_srgb;
  // A custom destination is identified by its embedded content digest. A custom file
  // that is colorimetrically a built-in profile legitimately reopens as that built-in.
  const bool identified = profile.custom() ?
      metadata.profile_sha256 == profile.icc->sha256 && (profile.cmyk() ? metadata.interpretation == expected :
          metadata.interpretation != image_io::Interpretation::unsupported) :
      metadata.interpretation == expected;
  if (!exr && !identified)
    throw std::runtime_error("Encoded output did not retain its declared profile interpretation");
  if (preset.format == core::OutputFormat::png &&
      (result.bytes.size() < 26 || result.bytes[24] != preset.bit_depth || result.bytes[25] != 6))
    throw std::runtime_error("Encoded PNG did not retain RGBA precision at its bit depth");
  if (preset.format == core::OutputFormat::tiff && metadata.format != "tiff")
    throw std::runtime_error("Encoded TIFF failed format validation");
  result.file_bytes=result.bytes.size();
  result.encode_ms = std::chrono::duration<double,std::milli>(encoded-start).count();
  result.verify_ms = std::chrono::duration<double,std::milli>(Clock::now()-encoded).count();
  return result;
}
EncodedOutput encode_output_file(const std::filesystem::path& file,std::uint32_t width,
    std::uint32_t height,const core::RasterExportPreset& preset,core::Color background,
    const image_io::OutputRowProducer& produce,std::stop_token stop,std::function<void()> verifying,double resolution_ppi,core::OutputColorProfile profile,
    std::string description,bool values) {
  validate_output_preset(preset,background);
  validate_output_profile(preset,profile);
  image_io::FileOutputOptions options;
  options.description=std::move(description);
  options.values=values;
  options.resolution_ppi=resolution_ppi;
  options.profile=profile;
  options.cmyk=profile.cmyk();
  switch(preset.format) {
    case core::OutputFormat::png: options.format=image_io::FileOutputFormat::png; break;
    case core::OutputFormat::jpeg: {
      options.format=image_io::FileOutputFormat::jpeg;
      const auto matte=core::color_in_space(background,core::ColorSpace::linear_srgb);
      options.background=color::Pixel{float(matte.red),float(matte.green),float(matte.blue),1};
      break;
    }
    case core::OutputFormat::exr: options.format=image_io::FileOutputFormat::exr; break;
    case core::OutputFormat::tiff: options.format=image_io::FileOutputFormat::tiff; break;
    default: throw std::runtime_error("Unsupported output format");
  }
  options.jpeg_quality=int(preset.jpeg_quality);
  options.png_compression_level=int(preset.png_compression_level);
  options.bit_depth=int(preset.bit_depth);
  options.full_float=preset.exr_full_float;
  options.exr_compression=image_compression(preset.exr_compression);
  options.exr_dwa_compression_level=static_cast<float>(preset.exr_dwa_compression_level);
  EncodedOutput result;
  result.encode_ms=image_io::encode_output_file(file,width,height,options,produce,stop);
  result.file_bytes=std::filesystem::file_size(file);
  if(verifying) verifying();
  const auto started=std::chrono::steady_clock::now();
  result.verified=verify_output_in_process(file,width,height,preset,stop,profile);
  result.verify_ms=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-started).count();
  return result;
}
} // namespace vecto::application
