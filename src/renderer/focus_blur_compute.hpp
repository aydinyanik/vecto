#pragma once
// Focus Blur compute job: buffer layout and pass list for focus_blur_compute.hlsl
// (the lens-independent scene, P0, and its debug views) and
// focus_blur_gather_compute.hlsl (the lens blur, DOF-R2). P0 lives in a persistent
// store and is rebuilt only when the beauty or depth input changes.

#include "buffer_compute.hpp"

#include <cstdint>
#include <memory>
#include <vector>

class SkImage;
class SkSurface;

namespace vecto::renderer::detail {

// Push constants, word for word the cbuffer of focus_blur_compute.hlsl.
struct FocusBlurDispatch final {
  std::uint32_t width{}, height{}, pitch{}, phase{};
  std::uint32_t input_bottom_up{}, depth_bottom_up{}, lens_bottom_up{}, lens_b_bottom_up{};
  std::uint32_t depth_offset{}, lens_offset{}, output_offset{}, moment_offset{};
  std::uint32_t cut_offset{}, sample_offset{}, frag_offset{}, layer_offset{};
  std::uint32_t layer_pyramid_offset{}, levels{}, view{};
  std::uint32_t minimum_cells{};  // gather quality: cells across a source's radius (3, 5, 8)
  std::uint32_t lens_maps{};      // kFocusBlurLensMaps, kFocusBlurIrisMap, kFocusBlurApertureMap, blades << kFocusBlurBladesShift
  float blade_curvature{1}, iris_rotation{}, iris_aspect{1};  // A round iris unless set.
  float focus_distance{}, f_stop{}, focal_length{}, sensor_width{};
  float blur_scale{}, maximum_blur{}, unit_millimeters{}, image_width_pixels{};
};
static_assert(sizeof(FocusBlurDispatch) == 128, "push constants must stay within 128 bytes");

inline constexpr std::uint32_t kFocusBlurLensMaps = 1, kFocusBlurIrisMap = 2, kFocusBlurApertureMap = 4, kFocusBlurBladesShift = 8;

// Shader view indices; Result runs the gather program after the scene passes.
enum class FocusBlurComputeView : std::uint32_t { result = 0, focus = 1, layers = 2, layer_0 = 3, layer_1 = 4, layer_2 = 5 };

struct FocusBlurLayout final {
  FocusBlurDispatch dispatch;
  std::uint64_t job_bytes{};    // the runner's job buffer
  std::uint64_t store_bytes{};  // the persistent P0 store (0 when the view needs no scene)
  std::uint32_t lens_pitch{};   // row bytes of a lens map
  std::uint32_t lens_b_offset{}, iris_offset{}, aperture_offset{};
};

// Offsets for a `width` x `height` raster; `scene` adds the P0 scratch and store,
// `lens_maps` the two F32 per-pixel lens images, `iris_map` the F32 per-pixel iris image,
// `aperture` the artwork aperture's atlas.
[[nodiscard]] FocusBlurLayout focus_blur_layout(std::uint32_t width, std::uint32_t height, bool scene, bool lens_maps,
                                                bool iris_map = false, bool aperture = false);

// The passes of one job: the scene rebuild (dispatched indirectly from the store,
// so an unchanged scene launches nothing) when `scene`, then the view (for Result,
// the gather; focus_blur_compute assigns its program).
[[nodiscard]] std::vector<BufferComputePass> focus_blur_passes(const FocusBlurDispatch&, bool scene);

struct FocusBlurInputs final {
  sk_sp<SkImage> beauty;
  sk_sp<SkImage> depth;   // the depth Image drawn pixel-aligned, premultiplied by coverage
  sk_sp<SkImage> lens_a;  // optional F32: focus distance, f-stop, focal length, 1
  sk_sp<SkImage> lens_b;  // optional F32: sensor width, blur scale, maximum blur, 1
  sk_sp<SkImage> iris{};  // optional F32: blades, curvature, rotation, aspect
  sk_sp<SkImage> aperture{};  // optional: focus_blur_aperture_atlas
};

// Runs the job into `output` (top-left origin, same size as the inputs).
[[nodiscard]] bool focus_blur_compute(SkSurface& output, const FocusBlurInputs&, FocusBlurLayout layout,
                                      std::shared_ptr<BufferComputeStore> store);

}  // namespace vecto::renderer::detail
