#pragma once

#include "lens_flare_features_shader.hpp"
#include "vecto/core/evaluated_lens_flare.hpp"
#include "include/core/SkColor.h"
#include "include/core/SkM44.h"
#include "include/core/SkRect.h"

#include <array>
#include <cstddef>
#include <vector>

namespace vecto::renderer::detail {
// Lens Flare instances packed into the flare shader's uniform batches
// (skia_lens_flare.cpp): kLensFlareBatch instances per draw, each batch over the union
// of its instances' extents.
struct Batch final {
  std::array<SkV4, kLensFlareBatch> geo{}, form{}, ring{}, tint{}, axis{}, tint2{}, extra{}, occlusion{}, spot{};
  int count{};
  bool extended{}; // holds an LF-2a kind
  bool featured{}; // holds an LF-7 value the earlier variants cannot draw (implies extended)
  LensFlareFeatureArrays features;
  bool first{};    // replaces what is under it (composites the input) instead of adding
  core::Rect area;  // clipped to the frame
  core::Rect reach; // before that clip: Lens Dirt's scattering pass also sees outside the frame
};

// Population lights (LF-4a): each light's working colour (the shader's `light` is
// then white) and its disc radius, which the occluded population variant moves by.
// Bright Spots (LF-4b) also know how far a light may move from its cell centre
// (`reach`, artboard units per axis) and the largest Size by Area factor.
struct PopulationPack final {
  std::vector<SkColor4f> colors;
  std::vector<float> radii;
  bool spots{};
  double reach{}, scale{1};
};

// The instance's conservative extent in artboard units (`px`: one device pixel).
[[nodiscard]] core::Rect lens_flare_instance_bounds(const core::LensFlareInstance&, double px);
[[nodiscard]] core::Rect lens_flare_unite(const core::Rect& a, const core::Rect& b);
[[nodiscard]] core::Rect lens_flare_intersect(const core::Rect& a, const core::Rect& b);
// The instances in batches (Lens Dirt and Texture instances draw in their own passes).
// `reach` widens each instance by how far an occluded glow may move (0 without
// occluders; a population light moves by its own disc radius).
[[nodiscard]] std::vector<Batch> pack_batches(const std::vector<core::LensFlareInstance>& instances,
                                              double units_per_pixel, const core::Rect& frame, double reach,
                                              const PopulationPack* population = nullptr);
[[nodiscard]] SkRect lens_flare_sk_rect(const core::Rect& rect);
} // namespace vecto::renderer::detail
