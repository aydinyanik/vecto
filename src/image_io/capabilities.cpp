#include "vecto/image_io/image_io.hpp"
#include "image_io_internal.hpp"
#include <OpenImageIO/imageio.h>
#include <mutex>

namespace vecto::image_io::detail {
namespace {
// OIIO's process-wide channel check, a bound on corrupt headers: Photoshop stores up to 56
// channels in a TIFF. Only color and alpha are decoded; each decode refuses layouts it cannot show.
constexpr int kSourceChannels = 64;
}  // namespace

void initialize_codec_runtime(int native_header_mib) {
  if(native_header_mib!=core::image_limits::native_header_mib && native_header_mib!=512)
    throw std::runtime_error("Invalid codec process role");
  static std::once_flag initialized;
  static int selected_limit{};
  std::call_once(initialized,[native_header_mib] {
    if (!OIIO::attribute("threads",1) || !OIIO::attribute("exr_threads",1) ||
        !OIIO::attribute("limits:channels",kSourceChannels) ||
        !OIIO::attribute("limits:imagesize_MB",native_header_mib) ||
        !OIIO::attribute("limits:resolution",int(core::image_limits::dimension)))
      throw std::runtime_error("Unable to initialize bounded image codec runtime");
    selected_limit=native_header_mib;
  });
  if(selected_limit!=native_header_mib)
    throw std::runtime_error("Output verification must run in its own codec process");
}
}

namespace vecto::image_io {
std::vector<FormatCapability> format_capabilities() {
  detail::initialize_codec_runtime();
  constexpr const char* formats[]{"jpeg","png","openexr","tiff","targa","dds",
    "bmp","hdr","psd","pnm","webp","jpeg2000","dpx"};
  std::vector<FormatCapability> result;
  const auto readers = "," + std::string(OIIO::get_string_attribute("input_format_list")) + ",";
  const auto writers = "," + std::string(OIIO::get_string_attribute("output_format_list")) + ",";
  for (const auto* format : formats) {
    const auto token = "," + std::string(format) + ",";
    FormatCapability entry{format,readers.find(token)!=std::string::npos,
                           writers.find(token)!=std::string::npos};
    if (entry.read) {
      const auto reader = OIIO::ImageInput::create(format);
      entry.memory_read = reader && reader->supports("ioproxy");
    }
    if (entry.write) {
      const auto writer = OIIO::ImageOutput::create(format);
      entry.memory_write = writer && writer->supports("ioproxy");
    }
    result.push_back(std::move(entry));
  }
  return result;
}
}  // namespace vecto::image_io
