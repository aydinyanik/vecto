#pragma once
#include <array>
#include <optional>
#include <string_view>

namespace vecto::core {
// Seamless Blend is gradient-domain (Poisson) cloning onto the artwork behind:
// the artwork keeps its own detail (gradients) while its colors are re-solved so
// they meet the backdrop exactly at the coverage edge. Match Colors follows the
// artwork's gradients, Mix Textures keeps whichever of the artwork's or the
// backdrop's gradients is stronger, and Detail Only keeps the artwork's
// luminance detail on the backdrop's colors.
enum class SeamlessBlendMode { match_colors, mix_textures, detail_only };
inline constexpr std::array<std::string_view, 3> seamless_blend_mode_names{"match_colors", "mix_textures", "detail_only"};
inline constexpr std::array<std::string_view, 3> seamless_blend_mode_labels{"Match Colors", "Mix Textures", "Detail Only"};
[[nodiscard]] std::string_view seamless_blend_mode_name(SeamlessBlendMode) noexcept;
[[nodiscard]] std::optional<SeamlessBlendMode> parse_seamless_blend_mode(std::string_view) noexcept;
struct SeamlessBlendSettings final {
  double object_detail{1.0};    // Gain on the artwork's own gradients; zero flattens it into the backdrop.
  double backdrop_texture{1.0}; // Gain on backdrop gradients competing with the artwork's (Mix Textures).
  SeamlessBlendMode mode{SeamlessBlendMode::match_colors};
  friend bool operator==(const SeamlessBlendSettings&, const SeamlessBlendSettings&) = default;
};
struct SeamlessBlendPatch final {
  std::optional<double> object_detail, backdrop_texture;
  std::optional<SeamlessBlendMode> mode{};
  friend bool operator==(const SeamlessBlendPatch&, const SeamlessBlendPatch&) = default;
};
struct SeamlessBlendParameter final {
  std::string_view property, label;
  double SeamlessBlendSettings::* member;
  std::optional<double> SeamlessBlendPatch::* patch;
  double minimum, maximum, neutral, display_scale, scrub_step;
};
// Both numbers are per-pixel Field targets. Mask neutral 0 flattens the
// artwork's detail (Object Detail) or ignores the backdrop's (Backdrop Texture).
inline constexpr std::array<SeamlessBlendParameter, 2> kSeamlessBlendParameters{{
    {"seamless_blend.object_detail", "Object Detail", &SeamlessBlendSettings::object_detail,
        &SeamlessBlendPatch::object_detail, 0, 2, 0, 100, 1},
    {"seamless_blend.backdrop_texture", "Backdrop Texture", &SeamlessBlendSettings::backdrop_texture,
        &SeamlessBlendPatch::backdrop_texture, 0, 2, 0, 100, 1},
}};
[[nodiscard]] bool seamless_blend_parameter_applies(const SeamlessBlendSettings&, std::string_view property) noexcept;
void apply_seamless_blend_patch(SeamlessBlendSettings&, const SeamlessBlendPatch&);
[[nodiscard]] bool valid_seamless_blend(const SeamlessBlendSettings&) noexcept;
} // namespace vecto::core
