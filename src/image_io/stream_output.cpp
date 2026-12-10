#include "stream_output_internal.hpp"
#include "output_scanlines.hpp"
#include "cmyk_codec.hpp"
#include <fstream>
#include <chrono>

namespace vecto::image_io {
double encode_output_file(const std::filesystem::path& file,std::uint32_t width,
    std::uint32_t height,FileOutputOptions options,const OutputRowProducer& produce,std::stop_token stop) {
  using Clock=std::chrono::steady_clock;
  auto started=Clock::now();
  detail::cancelled(stop); detail::initialize_codec_runtime();
  detail::validate_stream_size(width,height);
  if(!produce) throw std::runtime_error("Output row producer is unavailable");
  if(options.cmyk!=options.profile.cmyk()) throw std::runtime_error("CMYK output route does not match its destination profile");
  if(options.cmyk && options.format!=FileOutputFormat::tiff) throw std::runtime_error(detail::kCmykRgbFormatError);
  const auto* extension=detail::output_extension(options.format);
  double elapsed{};
  const auto stream=[&](auto& rows) {
    elapsed=std::chrono::duration<double,std::milli>(Clock::now()-started).count();
    produce([&](std::uint32_t y,std::span<const color::Pixel> pixels) {
      detail::cancelled(stop);
      if(pixels.size_bytes()>4ULL*1024*1024)
        throw std::runtime_error("Output producer exceeded the 4 MiB readback strip limit");
      const auto begin=Clock::now(); rows.write(y,pixels);
      elapsed+=std::chrono::duration<double,std::milli>(Clock::now()-begin).count();
    });
    started=Clock::now(); rows.close();
  };
  if(options.cmyk) {
    std::ofstream output(file,std::ios::binary|std::ios::trunc);
    if(!output) throw std::runtime_error("CMYK TIFF output could not be opened");
    detail::CmykTiffWriter rows(width,height,options.bit_depth,options.profile,options.resolution_ppi,
        [&](std::span<const std::uint8_t> bytes) {
          output.write(reinterpret_cast<const char*>(bytes.data()),std::streamsize(bytes.size()));
          if(!output) throw std::runtime_error("CMYK TIFF output write failed");
        },stop);
    stream(rows);
    output.close();
    if(!output) throw std::runtime_error("CMYK TIFF output close failed");
  } else {
    auto writer=OIIO::ImageOutput::create(extension);
    if(!writer) throw std::runtime_error("Output codec is unavailable: "+std::string(extension));
    detail::OutputScanlines rows(*writer,width,height,extension,options.background,
        options.jpeg_quality,options.png_compression_level,options.exr_compression,
        options.exr_dwa_compression_level,options.full_float,stop,options.profile,options.bit_depth,options.values);
    rows.set_resolution(options.resolution_ppi);
    rows.set_description(options.description);
    rows.open(detail::output_filename(file));
    stream(rows);
  }
  const auto size=std::filesystem::file_size(file);
  if(!size || size>1024ULL*1024*1024) throw std::runtime_error("Encoded output exceeds the 1 GiB file limit or is empty");
  return elapsed+std::chrono::duration<double,std::milli>(Clock::now()-started).count();
}
} // namespace vecto::image_io
