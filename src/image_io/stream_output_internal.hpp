#pragma once
#include "vecto/image_io/stream_output.hpp"
#include "image_io_internal.hpp"

namespace vecto::image_io::detail {
inline const char* output_extension(FileOutputFormat format) {
  switch(format) {
    case FileOutputFormat::png: return "png";
    case FileOutputFormat::jpeg: return "jpg";
    case FileOutputFormat::exr: return "exr";
    case FileOutputFormat::tiff: return "tif";
  }
  throw std::runtime_error("Unsupported streamed output format");
}
inline std::string output_filename(const std::filesystem::path& file) {
  const auto utf8=file.u8string(); return {utf8.begin(),utf8.end()};
}
inline void validate_stream_size(std::uint32_t width,std::uint32_t height) {
  // 64 Mi pixels: application::maximum_output_pixels, an 8192 x 8192 Material texture (MAT-013).
  if(!width || !height || width>16384 || height>16384 || std::uint64_t(width)*height>64ULL*1024*1024)
    throw std::runtime_error("Streamed output exceeds its dimension/frame limit");
}
} // namespace vecto::image_io::detail

namespace vecto::image_io {
// Linked only into the verifier executable, never called in the editor process.
[[nodiscard]] DecodedImage verify_output_file(const std::filesystem::path&,
    std::uint32_t width,std::uint32_t height,FileOutputOptions,std::stop_token = {});
}
