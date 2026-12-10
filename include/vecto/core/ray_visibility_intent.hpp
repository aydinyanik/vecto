#pragma once
#include <array>
#include <cstddef>
#include <string_view>

namespace vecto::core {
// Which rays see a 3D object (docs/features/solids-3d.md, "Ray visibility"): a solid, a 3D
// primitive or an imported model inside a 3D Layer.
// Primary: the rays from the camera, and so the raster view too. Secondary: every other ray;
// while it is off, the five kinds below are off whatever they hold.
struct RayVisibilityIntent final {
  bool primary{true};
  bool secondary{true};
  bool shadows{true};      // Blocks light on its way to other surfaces.
  bool ao{true};           // Darkens the artistic Ambient Occlusion of other surfaces.
  bool reflections{true};  // Seen by glossy and mirror reflection rays.
  bool refractions{true};  // Seen by rays transmitted through other surfaces.
  bool diffuse{true};      // Seen by diffuse bounce and volume scatter rays (indirect light).
  friend bool operator==(const RayVisibilityIntent&, const RayVisibilityIntent&) = default;
};

// One switch, as a solid tag (`solid.visibility.*`) and an imported model (`gltf.visibility.*`)
// author it. Boolean, Step animation.
struct RayVisibilityFlag final {
  std::string_view solid_id, gltf_id, label;
  bool RayVisibilityIntent::* member;
};
inline constexpr std::string_view kSolidVisibilityPrefix = "solid.visibility.";
inline constexpr std::string_view kGltfVisibilityPrefix = "gltf.visibility.";
inline constexpr std::array kRayVisibilityFlags{
    RayVisibilityFlag{"solid.visibility.primary", "gltf.visibility.primary", "Primary Ray Visible",
                      &RayVisibilityIntent::primary},
    RayVisibilityFlag{"solid.visibility.secondary", "gltf.visibility.secondary", "Secondary Ray Visible",
                      &RayVisibilityIntent::secondary},
    RayVisibilityFlag{"solid.visibility.shadows", "gltf.visibility.shadows", "Casts Shadows",
                      &RayVisibilityIntent::shadows},
    RayVisibilityFlag{"solid.visibility.ao", "gltf.visibility.ao", "Casts AO", &RayVisibilityIntent::ao},
    RayVisibilityFlag{"solid.visibility.reflections", "gltf.visibility.reflections", "Visible in Reflections",
                      &RayVisibilityIntent::reflections},
    RayVisibilityFlag{"solid.visibility.refractions", "gltf.visibility.refractions", "Visible in Refractions",
                      &RayVisibilityIntent::refractions},
    RayVisibilityFlag{"solid.visibility.diffuse", "gltf.visibility.diffuse", "Visible to GI",
                      &RayVisibilityIntent::diffuse},
};
inline constexpr std::size_t kRayVisibilityFlagCount = kRayVisibilityFlags.size();

}  // namespace vecto::core
