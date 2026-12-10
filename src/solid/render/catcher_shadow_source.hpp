#pragma once
// Catcher-space shadow sources for the Filament preview (docs/features/solids-3d.md,
// "Shadow catchers in the Filament preview"). Pure geometry on the CPU: the casters of a
// shadow catcher rasterized into small maps over the catcher's own plane. They depend on
// geometry, catchers, lights and AO only, never on the camera; the canvas turns them into
// a shadow image on the GPU (renderer/gltf/catcher_shadow_images.hpp).
#include "vecto/core/document_value_types.hpp"

#include <array>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

namespace vecto::solid {
struct Scene;
struct SolidCatcher;

// The longest side of a catcher's maps, in texels.
inline constexpr unsigned kCatcherShadowMaxSide = 512;
// At most this many area lights shape a catcher's shadow; weaker ones are left out.
inline constexpr unsigned kCatcherShadowMaxLights = 4;

// One area light's planar projected shadow on a catcher.
struct CatcherShadowLight final {
  // Per texel: the height above the catcher (world units) of the lowest occluder on the
  // segment from the texel centre to the light's centre; negative where nothing occludes.
  std::vector<float> blocker;
  float height{};  // The light's centre above the catcher (world units).
  float size{};    // The light's extent, sqrt(area) (world units).
  float weight{};  // Its share of the catcher's irradiance (with the sky's, sums to 1).
  float highest{}; // The highest blocker of `blocker` (world units).
};

// One catcher's maps. Texel (x, y) has its centre at quad coordinates
//   s = domain[0] + (x + .5) / width  * (domain[2] - domain[0])
//   t = domain[1] + (y + .5) / height * (domain[3] - domain[1])
// where (s, t) in [-1, 1] spans the catcher: plane-local (s * Width / 2, t * Height / 2),
// the corner order of core::catcher_outlines. The domain is the casters' reach, so it
// may extend past the catcher; nothing outside [-1, 1] is shaded.
struct CatcherShadowSource final {
  core::Uuid owner;
  std::uint32_t participant{~0u};
  float opacity{1};                    // Plane opacity, base colour alpha and layer opacity.
  bool shadows_on_transparent{true};
  std::array<float, 4> domain{-1, -1, 1, 1};
  unsigned width{}, height{};
  float texel{};                       // World size of one (square) texel.
  // Orthographic caster heights above the catcher's front (world units) per texel:
  // the lowest and highest surface over it. `highest` <= 0: no caster.
  std::vector<float> lowest, highest;
  float tallest{};                     // The highest caster height (world units).
  float sky_weight{};                  // The sky's share of the catcher's irradiance.
  float search_radius{};               // World radius of the sky occlusion search.
  float ao_strength{}, ao_radius{};    // The catcher material's AO; radius in world units.
  std::vector<CatcherShadowLight> lights;
};

struct CatcherShadowSet final {
  std::vector<CatcherShadowSource> catchers;
};

// Identifies every input of build_catcher_shadows except mesh contents, which callers
// track themselves (SolidSceneChange::meshes): equal keys build equal sources.
[[nodiscard]] std::uint64_t catcher_shadow_key(const Scene& scene, std::span<const SolidCatcher> catchers);
// The shadow sources of every catcher of `scene` that something shadows. `catchers` are
// the frame's catchers in input order; like SolidSceneCache, zero-size ones have no
// instance. Empty when no catcher receives a shadow.
[[nodiscard]] std::shared_ptr<const CatcherShadowSet> build_catcher_shadows(
    const Scene& scene, std::span<const SolidCatcher> catchers);
}  // namespace vecto::solid
