#pragma once
#include <cstdint>

namespace vecto::core {
enum class Av1Container { webm, mp4 };
enum class Av1RateControl { constant_quality, variable_bitrate, constant_bitrate, lossless };
enum class Av1Chroma { yuv420, yuv422, yuv444 };
enum class Av1Tune { psnr, ssim };
// Delivery settings, not animation targets. Lossless refers to the converted YUV
// samples; SDR transfer conversion and chroma subsampling still precede encoding.
struct Av1Settings final {
  Av1Container container{Av1Container::webm};
  Av1RateControl rate_control{Av1RateControl::constant_quality};
  std::uint32_t quality{30}, bitrate_kbps{4000}, speed{6}, bit_depth{10};
  Av1Chroma chroma{Av1Chroma::yuv420};
  std::uint32_t keyframe_interval{240}, lookahead{25};
  Av1Tune tune{Av1Tune::psnr};
  std::uint32_t adaptive_quantization{}, tile_columns{}, tile_rows{}, threads{};
  bool row_multithreading{true}, error_resilient{};
  friend bool operator==(const Av1Settings&, const Av1Settings&) = default;
};
[[nodiscard]] inline bool valid_av1_settings(const Av1Settings& v) noexcept {
  return (v.container==Av1Container::webm || v.container==Av1Container::mp4) &&
      (v.rate_control==Av1RateControl::constant_quality || v.rate_control==Av1RateControl::variable_bitrate ||
       v.rate_control==Av1RateControl::constant_bitrate || v.rate_control==Av1RateControl::lossless) &&
      v.quality<=63 && v.bitrate_kbps>=1 && v.bitrate_kbps<=1000000 && v.speed<=8 &&
      (v.bit_depth==8 || v.bit_depth==10 || v.bit_depth==12) &&
      (v.chroma==Av1Chroma::yuv420 || v.chroma==Av1Chroma::yuv422 || v.chroma==Av1Chroma::yuv444) &&
      v.keyframe_interval>=1 && v.keyframe_interval<=10000 && v.lookahead<=35 &&
      (v.tune==Av1Tune::psnr || v.tune==Av1Tune::ssim) && v.adaptive_quantization<=3 &&
      v.tile_columns<=6 && v.tile_rows<=6 && v.tile_columns+v.tile_rows<=9 && v.threads<=256;
}
} // namespace vecto::core
