#include "vecto/color/processor.hpp"
#include "bundled_color_config.hpp"
#include <OpenColorIO/OpenColorIO.h>
#include <algorithm>
#include <cmath>
#include <sstream>
#include <stdexcept>
#include <vector>

namespace vecto::color {
namespace ocio = OCIO_NAMESPACE;
// The bundled config is immutable: parse and validate it once per process.
// Thread-safe static initialization retries if parsing throws.
namespace {
ocio::ConstConfigRcPtr bundled_config() {
  static const ocio::ConstConfigRcPtr config = [] {
    std::istringstream source(detail::bundled_config);
    auto parsed = ocio::Config::CreateFromStream(source);
    parsed->validate();
    return parsed;
  }();
  return config;
}
}  // namespace
class Processor::Impl final {
 public:
  explicit Impl(Direction direction) {
    const auto config = bundled_config();
    // Explicit context: process OCIO/OCIO_ACTIVE_* variables never choose policy.
    auto context = ocio::Context::Create();
    const bool input = direction == Direction::srgb_to_working;
    const auto processor = config->getProcessor(context,
        input ? "srgb" : "linear-srgb", input ? "linear-srgb" : "srgb");
    cpu = processor->getOptimizedCPUProcessor(ocio::BIT_DEPTH_F32,
        ocio::BIT_DEPTH_F32, ocio::OPTIMIZATION_LOSSLESS);
    id = std::string(detail::bundled_config_sha256) + ":" + processor->getCacheID();
    auto descriptor = ocio::GpuShaderDesc::CreateShaderDesc();
    descriptor->setLanguage(ocio::GPU_LANGUAGE_GLSL_4_0);
    descriptor->setFunctionName("vecto_ocio");
    descriptor->setResourcePrefix("vecto_color_");
    processor->getOptimizedGPUProcessor(ocio::OPTIMIZATION_LOSSLESS)
        ->extractGpuShaderInfo(descriptor);
    if (descriptor->getNumTextures() || descriptor->getNum3DTextures() ||
        descriptor->getNumUniforms()) {
      throw std::runtime_error("Bundled sRGB processor unexpectedly requires GPU resources");
    }
    shader = descriptor->getShaderText();
  }
  ocio::ConstCPUProcessorRcPtr cpu;
  std::string id;
  std::string shader;
};

Processor::Processor(Direction direction) : impl_(std::make_unique<Impl>(direction)) {}
Processor::~Processor() = default;
Processor::Processor(Processor&&) noexcept = default;
Processor& Processor::operator=(Processor&&) noexcept = default;
void Processor::apply(std::span<Pixel> pixels, bool premultiplied) const {
  if (pixels.empty()) return;
  for (const auto& pixel : pixels) {
    for (float value : pixel) {
      if (!std::isfinite(value)) throw std::invalid_argument("Nonfinite color sample");
    }
    if (pixel[3] < 0 || pixel[3] > 1) throw std::invalid_argument("Invalid coverage alpha");
    if (premultiplied && pixel[3] > 0) {
      for (int channel = 0; channel < 3; ++channel)
        if (!std::isfinite(pixel[channel] / pixel[3]))
          throw std::invalid_argument("Unassociated color exceeds float range");
    }
  }
  // Asset/export callers budget this staging buffer. It makes finite-input
  // overflow and processor exceptions failure-atomic for the complete batch.
  std::vector<Pixel> staged(pixels.begin(), pixels.end());
  for (auto& pixel : staged) {
    const float alpha = pixel[3];
    if (alpha == 0) { pixel = {}; continue; }
    if (premultiplied) for (int c = 0; c < 3; ++c) pixel[c] /= alpha;
  }
  // One strided RGB image preserves coverage while letting OCIO batch/SIMD the
  // transform. Calling applyRGB for each output pixel serializes frame export.
  ocio::PackedImageDesc image(staged.data(), static_cast<long>(staged.size()), 1,
      3, ocio::BIT_DEPTH_F32, sizeof(float), sizeof(Pixel), ocio::AutoStride);
  impl_->cpu->apply(image);
  for (auto& pixel : staged) {
    const float alpha = pixel[3];
    if (alpha == 0) { pixel = {}; continue; }
    if (premultiplied) for (int c = 0; c < 3; ++c) pixel[c] *= alpha;
    for (float value : pixel) {
      if (!std::isfinite(value)) throw std::overflow_error("Color transform exceeds float range");
    }
  }
  std::copy(staged.begin(), staged.end(), pixels.begin());
}
const std::string& Processor::cache_id() const noexcept { return impl_->id; }
const std::string& Processor::gpu_shader() const noexcept { return impl_->shader; }
std::string Processor::config_identity() { return detail::bundled_config_sha256; }
}  // namespace vecto::color
