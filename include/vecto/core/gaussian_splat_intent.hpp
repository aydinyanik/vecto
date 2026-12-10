#pragma once
#include "vecto/core/effector_field_intent.hpp"
#include "vecto/core/splat_point_mask.hpp"

#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace vecto::core {

// Authored settings of a Gaussian Splat reference (gaussian-splats.md 3.2). The capture
// itself is the owning ImageIntent's link; decoded buffers are disposable cache.
enum class SplatViewDependence : std::int64_t { full, diffuse_only };
enum class SplatInputSpace : std::int64_t { automatic, srgb, linear_srgb };
enum class SplatBlendSpace : std::int64_t { capture, scene_linear };
// Per-splat normals for relighting and Offset (section 6, GS-004): Fast is the thinnest
// axis turned to face the camera; Exact the decode-time neighbourhood normal
// (GaussianSplatSource::normals), falling back to Fast for a source without them.
enum class SplatNormals : std::int64_t { fast, exact };

struct GaussianSplatIntent final {
  double opacity{100};      // Percent; multiplies every splat's opacity.
  double size{100};         // Percent; multiplies every splat's scale. 0 hides the capture.
  std::int64_t view_dependence{};  // SplatViewDependence
  std::int64_t input_space{};      // SplatInputSpace
  std::int64_t blend_space{};      // SplatBlendSpace
  double min_opacity{};     // Percent; splats fainter than this are culled.
  double max_size{};        // Layer units (metres); 0 is off. Larger splats are culled.
  // Layer units (metres): moves every splat along its normal (section 8, GS-003); the base
  // that the Offset Field target scales. 0 leaves the capture as trained.
  double offset{};
  // Relighting (section 6, GS-004), an approximation; percentages. Light Response blends
  // the captured colour with the colour lit by the 3D Layer's lights (0 draws the capture
  // and costs nothing); Delight pulls the albedo's luminance toward the capture's median;
  // Captured Specular keeps the view-dependent bands on top of the lit albedo.
  double light_response{};
  double delight{};
  double captured_specular{100};
  std::int64_t normals{};  // SplatNormals
  // Shadows (section 7, GS-005), only drawn while Light Response is above 0: Cast Shadows adds
  // the capture to the light-space opacity grid of the 3D Layer's Area Lights; Receive Shadows
  // lets its splats sample that grid (self-shadowing).
  bool cast_shadows{true};
  bool receive_shadows{true};
  bool crop{};
  bool invert_crop{};
  // Object space (the file's space), so animating the transform never changes the
  // cropped set. Place sets them to the robust bounds.
  std::array<double, 3> crop_center{};
  std::array<double, 3> crop_size{1, 1, 1};
  // Last decoded revision's facts, kept so a missing file still shows its bounds box
  // and the inspector its size. Source metadata like ImageIntent::width; not animated.
  std::array<double, 3> robust_minimum{-0.5, -0.5, -0.5};
  std::array<double, 3> robust_maximum{0.5, 0.5, 0.5};
  std::uint64_t splat_count{};
  std::int64_t sh_degree{};
  std::int64_t lobes{};    // Spherical-beta lobes per splat.
  bool antialiased{};      // Trained with the antialiased rasterizer.
  // A KHR_gaussian_splatting primitive of the glTF reference this object sits under
  // (section 11, GS-002): the file's mesh and primitive indices; -1 for capture files.
  // Source binding like the link itself; not animated.
  std::int64_t gltf_mesh{-1};
  std::int64_t gltf_primitive{-1};
  // Deleted points (section 12): the splats of the linked file this object does not show. They
  // belong to that file; Replace with another file shows all of its points. Not animated.
  SplatPointMask deleted;
  // Field layers (section 8, GS-003): Opacity, Splat Size and Offset targets sampled per
  // splat centre in layer space on the GPU.
  std::vector<FieldAssignment> fields;
  friend bool operator==(const GaussianSplatIntent&, const GaussianSplatIntent&) = default;
};

struct SplatNumberSpec final {
  std::string id, label;
  double& (*member)(GaussianSplatIntent&) noexcept;
  const double& (*read)(const GaussianSplatIntent&) noexcept;
  double minimum, maximum, step;
};
struct SplatBoolSpec final {
  std::string id, label;
  bool& (*member)(GaussianSplatIntent&) noexcept;
  const bool& (*read)(const GaussianSplatIntent&) noexcept;
};
struct SplatChoiceSpec final {
  std::string id, label;
  std::int64_t& (*member)(GaussianSplatIntent&) noexcept;
  const std::int64_t& (*read)(const GaussianSplatIntent&) noexcept;
  std::array<std::string_view, 3> choices{};  // Unused trailing entries are empty.
  [[nodiscard]] std::int64_t maximum() const noexcept {
    std::int64_t last = 0;
    for (std::size_t i = 0; i < choices.size(); ++i) {
      if (!choices[i].empty()) last = static_cast<std::int64_t>(i);
    }
    return last;
  }
};

[[nodiscard]] std::span<const SplatNumberSpec> splat_number_specs();
[[nodiscard]] std::span<const SplatBoolSpec> splat_bool_specs();
[[nodiscard]] std::span<const SplatChoiceSpec> splat_choice_specs();
[[nodiscard]] bool valid_splat_intent(const GaussianSplatIntent&) noexcept;

struct TransformIntent;
// Place (3.1): a uniform scale fitting the robust bounds' largest extent to 2 m, and the
// pivot on the robust-bounds centre so the capture sits on the placement position.
// Ordinary authored values; captures use the spatial Y-down, +Z forward convention,
// so no rotation is needed.
void fit_splat_placement(TransformIntent&, const GaussianSplatIntent&) noexcept;

}  // namespace vecto::core
