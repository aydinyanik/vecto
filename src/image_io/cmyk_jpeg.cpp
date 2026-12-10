#include "cmyk_codec.hpp"

#include <csetjmp>
#include <cstdio>
#include <stdexcept>
#include <string>

#include <jpeglib.h>

namespace vecto::image_io::detail {
namespace {
struct ErrorManager final {
  jpeg_error_mgr base;
  std::jmp_buf jump;
  char message[JMSG_LENGTH_MAX];
};
// libjpeg is C: errors leave through longjmp, never a C++ exception across its frames.
[[noreturn]] void on_error(j_common_ptr info) {
  auto* error = reinterpret_cast<ErrorManager*>(info->err);
  (*info->err->format_message)(info, error->message);
  std::longjmp(error->jump, 1);
}
void on_message(j_common_ptr, int) {}

// All C++ objects are owned by the caller, so a longjmp skips no destructor.
// Returns 0 (not CMYK), 1 (decoded) or 2 (cancelled); libjpeg errors longjmp out.
int read(jpeg_decompress_struct& info, ErrorManager& error, std::span<const std::uint8_t> bytes,
         const Limits& limits, std::stop_token& stop, CmykJpeg& result, std::vector<JSAMPLE>& row) {
  info.err = jpeg_std_error(&error.base);
  error.base.error_exit = on_error;
  error.base.emit_message = on_message;
  jpeg_create_decompress(&info);
  jpeg_mem_src(&info, bytes.data(), static_cast<unsigned long>(bytes.size()));
  jpeg_read_header(&info, TRUE);
  if (info.num_components != 4 || (info.jpeg_color_space != JCS_CMYK && info.jpeg_color_space != JCS_YCCK))
    return 0;
  info.out_color_space = JCS_CMYK;  // libjpeg undoes YCCK only; ink stays ink.
  pixel_count(info.image_width, info.image_height, limits);  // Throws only between libjpeg calls.
  jpeg_start_decompress(&info);
  if (info.output_components != 4) return 0;
  result.width = info.output_width;
  result.height = info.output_height;
  result.adobe_inverted = info.saw_Adobe_marker != 0;
  result.ink.resize(std::size_t(result.width) * result.height * 4);
  row.resize(std::size_t(result.width) * 4);
  while (info.output_scanline < info.output_height) {
    if (stop.stop_requested()) return 2;
    const auto y = info.output_scanline;
    JSAMPROW pointer = row.data();
    jpeg_read_scanlines(&info, &pointer, 1);
    auto* out = result.ink.data() + std::size_t(y) * row.size();
    for (std::size_t i = 0; i < row.size(); ++i) {
      const float value = row[i] / 255.F;
      out[i] = result.adobe_inverted ? 1.F - value : value;
    }
  }
  jpeg_finish_decompress(&info);
  return 1;
}
}  // namespace

std::optional<CmykJpeg> decode_cmyk_jpeg(std::span<const std::uint8_t> bytes, const Limits& limits,
                                         std::stop_token stop) {
  jpeg_decompress_struct info{};
  ErrorManager error{};
  CmykJpeg result;
  std::vector<JSAMPLE> row;
  int outcome = 0;
  try {
    if (setjmp(error.jump)) throw std::runtime_error(std::string("CMYK JPEG decode failed: ") + error.message);
    outcome = read(info, error, bytes, limits, stop, result, row);
  } catch (...) {
    jpeg_destroy_decompress(&info);
    throw;
  }
  jpeg_destroy_decompress(&info);
  if (outcome == 2) cancelled(stop);
  if (outcome != 1) return std::nullopt;
  return result;
}
}  // namespace vecto::image_io::detail
