#pragma once
#include <array>
#include <optional>
#include <string_view>

namespace vecto::core {
// Refine Matte: trimap-based closed-form matting. Keep and Remove hints (spatial
// Fields or drawn objects) mark definite foreground and background; every other
// pixel's alpha is solved from the local color-line model, which recovers hair,
// fur and soft edges. Rough Outline treats Keep as a loose cutout and solves an
// Edge Band around its outline. Scribbles first segments the subject the strokes
// point at (application::segment_matte) and solves the Edge Band around that.
enum class RefineMatteHints { rough_outline, scribbles };
enum class RefineMatteView { final, matte, trimap };
inline constexpr std::array<std::string_view, 2> refine_matte_hints_names{"rough_outline", "scribbles"};
inline constexpr std::array<std::string_view, 2> refine_matte_hints_labels{"Rough Outline", "Scribbles"};
inline constexpr std::array<std::string_view, 3> refine_matte_view_names{"final", "matte", "trimap"};
inline constexpr std::array<std::string_view, 3> refine_matte_view_labels{"Final", "Matte", "Trimap"};
[[nodiscard]] std::string_view refine_matte_hints_name(RefineMatteHints) noexcept;
[[nodiscard]] std::optional<RefineMatteHints> parse_refine_matte_hints(std::string_view) noexcept;
[[nodiscard]] std::string_view refine_matte_view_name(RefineMatteView) noexcept;
[[nodiscard]] std::optional<RefineMatteView> parse_refine_matte_view(std::string_view) noexcept;
struct RefineMatteSettings final {
  bool keep_luminance{}, remove_luminance{}, invert_keep{}, invert_remove{};
  double edge_band{16.0};      // Owner-local width solved around the Keep or segmented outline.
  double smoothness{0.2};      // Color-line regularization: 0 keeps the finest detail, 1 smooths.
  double decontaminate{1.0};   // Removes the estimated background color mixed into soft edges.
  RefineMatteHints hints{RefineMatteHints::scribbles};
  RefineMatteView view{RefineMatteView::final};
  friend bool operator==(const RefineMatteSettings&, const RefineMatteSettings&) = default;
};
struct RefineMattePatch final {
  std::optional<bool> keep_luminance{}, remove_luminance{}, invert_keep{}, invert_remove{};
  std::optional<double> edge_band, smoothness, decontaminate;
  std::optional<RefineMatteHints> hints{};
  std::optional<RefineMatteView> view{};
  friend bool operator==(const RefineMattePatch&, const RefineMattePatch&) = default;
};
struct RefineMatteParameter final {
  std::string_view property, label;
  double RefineMatteSettings::* member;
  std::optional<double> RefineMattePatch::* patch;
  double minimum, maximum, neutral, display_scale, scrub_step;
};
// Every numeric parameter is a per-pixel Field target. Mask neutral 0 gives no
// band, the sharpest solve and no decontamination.
inline constexpr std::array<RefineMatteParameter, 3> kRefineMatteParameters{{
    {"refine_matte.edge_band", "Edge Band", &RefineMatteSettings::edge_band, &RefineMattePatch::edge_band, 0, 500, 0, 1, .5},
    {"refine_matte.smoothness", "Smoothness", &RefineMatteSettings::smoothness, &RefineMattePatch::smoothness, 0, 1, 0, 100, 1},
    {"refine_matte.decontaminate", "Decontaminate", &RefineMatteSettings::decontaminate, &RefineMattePatch::decontaminate, 0, 1, 0, 100, 1},
}};
// Hint references and their Field parameter maps.
inline constexpr std::string_view kRefineMatteKeepSource = "refine_matte.keep_source";
inline constexpr std::string_view kRefineMatteRemoveSource = "refine_matte.remove_source";
inline constexpr std::string_view kRefineMatteKeepMap = "refine_matte.keep";
inline constexpr std::string_view kRefineMatteRemoveMap = "refine_matte.remove";
// Scribbles' segmented subject, bound by evaluation as a coverage map.
inline constexpr std::string_view kRefineMatteSegmentationMap = "refine_matte.segmentation";
void apply_refine_matte_patch(RefineMatteSettings&, const RefineMattePatch&);
[[nodiscard]] bool valid_refine_matte(const RefineMatteSettings&) noexcept;
} // namespace vecto::core
