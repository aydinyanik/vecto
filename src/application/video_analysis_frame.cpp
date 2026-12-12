#include "video_analysis_frame.hpp"
#include "video_codec.hpp"
#include "vecto/color/processor.hpp"
extern "C" {
#include <libavutil/pixdesc.h>
}
#include <algorithm>
#if defined(__SSE2__) || defined(_M_X64)
#include <emmintrin.h>
#endif
#include <cmath>
#include <cstring>
#include <stdexcept>

namespace vecto::application {
namespace {
// Linear light of every 8- or 16-bit code exactly as the managed frame path
// produces it: code / max -> bundled OCIO sRGB -> linear-sRGB -> half float.
// Each channel's luminance term per code, i.e. weight * linear light: the same
// float products the analyzer forms.
struct LumaTerms final { std::vector<float> r, g, b; };
LumaTerms luma_terms(std::size_t codes) {
  std::vector<color::Pixel> pixels(codes);
  for (std::size_t code = 0; code < codes; ++code) {
    const float value = float(code) / float(codes - 1);
    pixels[code] = {value, value, value, 1.F};
  }
  color::Processor(color::Direction::srgb_to_working).apply(pixels);
  LumaTerms terms{std::vector<float>(codes), std::vector<float>(codes), std::vector<float>(codes)};
  for (std::size_t code = 0; code < codes; ++code) {
    if (pixels[code][0] != pixels[code][1] || pixels[code][0] != pixels[code][2])
      throw std::runtime_error("The bundled sRGB transfer is not per channel");
    const float linear = core::half_to_float(core::float_to_half(pixels[code][0]));
    terms.r[code] = .2126F * linear; terms.g[code] = .7152F * linear; terms.b[code] = .0722F * linear;
  }
  return terms;
}
const LumaTerms& luma_table(bool deep) {
  if (deep) { static const auto table = luma_terms(65536); return table; }
  static const auto table = luma_terms(256);
  return table;
}
// The analyzer's luma with OpenCV's arithmetic order (cv::transform's
// left-to-right sum, opaque alpha, cv::sqrt, round-to-even 8-bit conversion),
// verified bit-exact for every 8-bit code triple. Builds do not contract to FMA.
template <class Code>
void encode_luma(const LumaTerms& t, const Code* codes, std::uint8_t* out, std::size_t pixels) noexcept {
  std::size_t i = 0;
#if defined(__SSE2__) || defined(_M_X64)
  const __m128 zero = _mm_setzero_ps(), one = _mm_set1_ps(1.F), scale = _mm_set1_ps(255.F);
  for (; i + 4 <= pixels; i += 4, codes += 16) {
    const __m128 r = _mm_setr_ps(t.r[codes[0]], t.r[codes[4]], t.r[codes[8]], t.r[codes[12]]);
    const __m128 g = _mm_setr_ps(t.g[codes[1]], t.g[codes[5]], t.g[codes[9]], t.g[codes[13]]);
    const __m128 b = _mm_setr_ps(t.b[codes[2]], t.b[codes[6]], t.b[codes[10]], t.b[codes[14]]);
    const __m128 encoded = _mm_min_ps(_mm_sqrt_ps(_mm_max_ps(_mm_add_ps(_mm_add_ps(r, g), b), zero)), one);
    __m128i q = _mm_cvtps_epi32(_mm_mul_ps(encoded, scale)); // MXCSR round-to-nearest-even
    q = _mm_packs_epi32(q, q); q = _mm_packus_epi16(q, q);
    const int packed = _mm_cvtsi128_si32(q); std::memcpy(out + i, &packed, 4);
  }
#endif
  for (; i < pixels; ++i, codes += 4) {
    const float encoded = std::min(std::sqrt(std::max(t.r[codes[0]] + t.g[codes[1]] + t.b[codes[2]], 0.F)), 1.F);
    out[i] = static_cast<std::uint8_t>(std::lrint(encoded * 255.F));
  }
}
// 64 bytes for the alignment, plus room for swscale's vector writers, which pass
// the end of the last row when the width is not a multiple of their block.
std::uint8_t* aligned(std::vector<std::uint8_t>& storage, std::size_t bytes) {
  storage.resize(bytes + 64 + 256);
  const auto address = reinterpret_cast<std::uintptr_t>(storage.data());
  return storage.data() + (64 - address % 64) % 64;
}
} // namespace

std::shared_ptr<VideoHostFrame> video_host_planes(const AVFrame& host, const AVFrame& properties,
    std::function<std::shared_ptr<const core::ImagePixels>()> software_decode) {
  if (host.format == AV_PIX_FMT_NV21) {
    return {};
  }
  const auto* layout = av_pix_fmt_desc_get(static_cast<AVPixelFormat>(host.format));
  const auto count = av_pix_fmt_count_planes(static_cast<AVPixelFormat>(host.format));
  if (!layout || (layout->flags & (AV_PIX_FMT_FLAG_RGB | AV_PIX_FMT_FLAG_HWACCEL | AV_PIX_FMT_FLAG_BE | AV_PIX_FMT_FLAG_PAL)) ||
      layout->log2_chroma_w != 1 || layout->log2_chroma_h != 1 || (count != 2 && count != 3) || layout->comp[0].depth > 16)
    return {};
  const unsigned depth = layout->comp[0].depth, sample = depth > 8 ? 2 : 1;
  const unsigned shift = sample == 2 && !layout->comp[0].shift ? 16 - depth : 0;  // LSB-aligned 3-plane formats
  auto result = std::make_shared<VideoHostFrame>();
  result->plane_count = unsigned(count);
  result->color = video_color(properties, depth);
  result->software_decode = std::move(software_decode);
  for (unsigned i = 0; i < result->plane_count; ++i) {
    auto& plane = result->planes[i];
    plane.width = i ? (unsigned(host.width) + 1) / 2 : unsigned(host.width);
    plane.height = i ? (unsigned(host.height) + 1) / 2 : unsigned(host.height);
    plane.channels = i && count == 2 ? 2 : 1;
    plane.row_bytes = plane.width * plane.channels * sample;
    plane.bytes.resize(std::size_t(plane.row_bytes) * plane.height);
    for (unsigned y = 0; y < plane.height; ++y) {
      auto* row = plane.bytes.data() + std::size_t(y) * plane.row_bytes;
      std::memcpy(row, host.data[i] + std::ptrdiff_t(y) * host.linesize[i], plane.row_bytes);
      if (shift) for (unsigned x = 0; x < plane.row_bytes; x += 2) {
        std::uint16_t value; std::memcpy(&value, row + x, 2); value = std::uint16_t(value << shift); std::memcpy(row + x, &value, 2);
      }
    }
  }
  return result;
}

VideoAnalysisLuma::~VideoAnalysisLuma() { sws_freeContext(scale_); }

std::shared_ptr<const core::AnalysisLuma> VideoAnalysisLuma::convert(const VideoHostFrame& frame) {
  const auto& color = frame.color;
  if (!supports(color) || (frame.plane_count != 2 && frame.plane_count != 3) || color.bit_depth < 8) return {};
  const unsigned width = frame.planes[0].width, height = frame.planes[0].height;
  const unsigned chroma_width = frame.planes[1].width, chroma_height = frame.planes[1].height;
  const bool deep = color.bit_depth > 8;
  const unsigned sample = deep ? 2 : 1, down = deep ? 16 - color.bit_depth : 0;
  // The software decoder's own planar layout (yuv420p / yuv420pNNle, 64-byte
  // aligned rows), so hardware NV12/P010 planes take the identical swscale path.
  const auto stride = [&](unsigned w) { return (std::size_t(w) * sample + 63) / 64 * 64; };
  const std::size_t luma_stride = stride(width), chroma_stride = stride(chroma_width);
  auto* base = aligned(planar_, luma_stride * height + 2 * chroma_stride * chroma_height);
  std::uint8_t* planes[4]{base, base + luma_stride * height, base + luma_stride * height + chroma_stride * chroma_height, nullptr};
  const int strides[4]{int(luma_stride), int(chroma_stride), int(chroma_stride), 0};
  const auto copy = [&](const VideoHostPlane& source, unsigned channel, std::uint8_t* target, std::size_t target_stride) {
    for (unsigned y = 0; y < source.height; ++y) {
      const auto* from = source.bytes.data() + std::size_t(y) * source.row_bytes;
      auto* to = target + y * target_stride;
      if (source.channels == 1 && !down) { std::memcpy(to, from, std::size_t(source.width) * sample); continue; }
      for (unsigned x = 0; x < source.width; ++x) {
        const auto at = (std::size_t(x) * source.channels + channel) * sample;
        if (!deep) { to[x] = from[at]; continue; }
        std::uint16_t value; std::memcpy(&value, from + at, 2); value = std::uint16_t(value >> down); std::memcpy(to + 2 * x, &value, 2);
      }
    }
  };
  copy(frame.planes[0], 0, planes[0], luma_stride);
  copy(frame.planes[1], 0, planes[1], chroma_stride);
  copy(frame.plane_count == 3 ? frame.planes[2] : frame.planes[1], frame.plane_count == 3 ? 0 : 1, planes[2], chroma_stride);
  const auto format = !deep ? AV_PIX_FMT_YUV420P : color.bit_depth == 9 ? AV_PIX_FMT_YUV420P9LE :
      color.bit_depth == 10 ? AV_PIX_FMT_YUV420P10LE : color.bit_depth == 12 ? AV_PIX_FMT_YUV420P12LE :
      color.bit_depth == 14 ? AV_PIX_FMT_YUV420P14LE : AV_PIX_FMT_YUV420P16LE;
  scale_ = sws_getCachedContext(scale_, int(width), int(height), format, int(width), int(height),
      deep ? AV_PIX_FMT_RGBA64 : AV_PIX_FMT_RGBA, SWS_BILINEAR, nullptr, nullptr, nullptr);
  if (!scale_) return {};
  // The managed path's matrices (sws_setColorspaceDetails); unknown tags keep BT.709.
  const auto* coefficients = sws_getCoefficients(color.kr == .2627F ? SWS_CS_BT2020 : color.kr == .299F ? SWS_CS_ITU601 : SWS_CS_ITU709);
  if (sws_setColorspaceDetails(scale_, coefficients, color.full_range, coefficients, 1, 0, 1 << 16, 1 << 16) < 0) return {};
  const std::size_t pixels = std::size_t(width) * height;
  std::uint8_t* rgb[4]{aligned(rgb_, pixels * 4 * sample), nullptr, nullptr, nullptr};
  const int rgb_stride[4]{int(width * 4 * sample), 0, 0, 0};
  sws_scale(scale_, planes, strides, 0, int(height), rgb, rgb_stride);
  auto result = std::make_shared<core::AnalysisLuma>();
  result->width = width; result->height = height; result->bytes.resize(pixels);
  if (deep) encode_luma(luma_table(true), reinterpret_cast<const std::uint16_t*>(rgb[0]), result->bytes.data(), pixels);
  else encode_luma(luma_table(false), rgb[0], result->bytes.data(), pixels);
  return result;
}
} // namespace vecto::application
