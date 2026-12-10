#pragma once
#include "vecto/core/gltf_source.hpp"
namespace vecto::core {
// Authored tag mapping: UV-origin pivot, degrees, frequency multipliers.
// -1 inherits the slot UV/wrap. Wrap values: 0 repeat, 1 clamp, 2 mirror.
struct GltfMapping final {
  int uv{-1};
  std::array<double,2> offset{}, scale{1,1};
  double rotation{};
  int wrap_u{-1},wrap_v{-1};
  friend bool operator==(const GltfMapping&,const GltfMapping&)=default;
};
struct GltfMappedTexture final {
  std::array<float,6> transform{1,0,0,0,1,0};
  std::array<float,4> normal_orientation{1,0,0,1};
  unsigned uv{};
  int wrap_s{10497},wrap_t{10497};
};
// Material transform, then tag transform, then sampler wrap. Singular mappings
// collapse the relevant UV axis and suppress tangent-space normal XY.
[[nodiscard]] GltfMappedTexture compose_gltf_mapping(const GltfTextureBinding&,
    const GltfTexture*,const GltfMapping& = {});
[[nodiscard]] bool valid_gltf_mapping(const GltfMapping&) noexcept;
}
