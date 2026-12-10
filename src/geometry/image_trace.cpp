#include "image_trace_internal.hpp"

#include <cmath>
#include <new>

namespace vecto::geometry {
ImageTraceResult trace_image(const core::ImagePixels& pixels, const core::ImageTraceIntent& intent,
                            const ImageTraceParallel& parallel) {
  ImageTraceResult result;
  const auto count = std::uint64_t(pixels.width)*pixels.height;
  if (!core::valid_image_trace_intent(intent)) result.error = "Invalid Image Trace parameters";
  else if (!count || count != pixels.half_rgba.size()) result.error = "Image Trace requires decoded native-resolution CPU pixels";
  else if (count > image_trace_detail::maximum_pixels) result.error = "Image Trace supports up to 16,777,216 native pixels per image";
  else {
    try {
      const image_trace_detail::TracePixels trace{pixels.width, pixels.height, core::float_pixels(pixels)};
      for (const auto& pixel : trace.rgba) for (const auto c : pixel) if (!std::isfinite(c)) {
        result.error = "Image Trace received non-finite image pixels"; return result;
      }
      const auto segmentation = image_trace_detail::segment(trace, intent, parallel);
      if (!segmentation.error.empty()) result.error = segmentation.error;
      else result = image_trace_detail::contours(segmentation, trace, intent, parallel);
    } catch (const std::bad_alloc&) { result.error = "Image Trace could not reserve native-resolution working memory"; }
  }
  return result;
}
} // namespace vecto::geometry
