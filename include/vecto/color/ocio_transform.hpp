#pragma once
#include "vecto/core/ocio_effect.hpp"
#include <array>
#include <memory>
#include <span>
#include <vector>

namespace vecto::color {
struct OcioConfigInfo final {
  std::vector<std::string> spaces, looks, named;
  std::vector<std::pair<std::string, std::vector<std::string>>> displays;
};
struct OcioTexture final {
  std::string sampler;
  unsigned width{}, height{}, edge{};
  bool linear{};
  std::vector<std::array<float, 4>> pixels;
};
struct OcioShader final {
  std::string source, cache_id;
  std::vector<OcioTexture> textures;
};
OcioConfigInfo ocio_config_info(const std::string& path);
core::OcioEffectPatch read_cdl(const std::string& path);
void write_cdl(const std::string& path, const core::OcioEffectSettings&);
// An explicit, immutable processor. OCIO owns the transform math and LUT
// interpolation; renderer adapters consume the generated shader and resources.
class OcioTransform final {
 public:
  OcioTransform(core::EffectType, const core::OcioEffectSettings&);
  ~OcioTransform();
  OcioTransform(OcioTransform&&) noexcept;
  OcioTransform& operator=(OcioTransform&&) noexcept;
  const OcioShader& shader() const noexcept;
  void apply(std::span<std::array<float, 4>> straight) const;
 private:
  class Impl;
  std::unique_ptr<Impl> impl_;
};
} // namespace vecto::color
