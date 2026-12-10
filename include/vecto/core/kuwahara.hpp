#pragma once
#include <array>
#include <optional>
#include <string_view>

namespace vecto::core {
enum class KuwaharaMode { classic, anisotropic, multi_scale };
inline constexpr std::array<std::string_view, 3> kuwahara_mode_names{"classic", "anisotropic", "multi_scale"};
inline constexpr std::array<std::string_view, 3> kuwahara_mode_labels{"Classic", "Anisotropic", "Multi-scale"};
[[nodiscard]] std::string_view kuwahara_mode_name(KuwaharaMode) noexcept;
[[nodiscard]] std::optional<KuwaharaMode> parse_kuwahara_mode(std::string_view) noexcept;
[[nodiscard]] bool kuwahara_parameter_applies(KuwaharaMode, std::string_view property) noexcept;
struct KuwaharaSettings final {
  double radius{6.0};       // Owner-local units; zero is identity.
  double anisotropy{1.0};   // Strength of structure-aligned elongation.
  double sharpness{8.0};    // Low-variance sector selection exponent.
  double smoothing{2.0};    // Structure tensor Gaussian sigma, owner-local units.
  KuwaharaMode mode{KuwaharaMode::anisotropic};
  friend bool operator==(const KuwaharaSettings&, const KuwaharaSettings&) = default;
};
struct KuwaharaPatch final {
  std::optional<double> radius, anisotropy, sharpness, smoothing;
  std::optional<KuwaharaMode> mode{};
  friend bool operator==(const KuwaharaPatch&, const KuwaharaPatch&) = default;
};
struct KuwaharaParameter final {
  std::string_view property, label;
  double KuwaharaSettings::* member;
  std::optional<double> KuwaharaPatch::* patch;
  double minimum, maximum, neutral, display_scale, scrub_step;
};
inline constexpr std::array<KuwaharaParameter, 4> kKuwaharaParameters{{
    {"kuwahara.radius", "Radius", &KuwaharaSettings::radius, &KuwaharaPatch::radius, 0, 100, 0, 1, 1},
    {"kuwahara.anisotropy", "Anisotropy", &KuwaharaSettings::anisotropy, &KuwaharaPatch::anisotropy, 0, 1, 0, 100, 1},
    {"kuwahara.sharpness", "Sharpness", &KuwaharaSettings::sharpness, &KuwaharaPatch::sharpness, 1, 16, 1, 1, 1},
    {"kuwahara.smoothing", "Structure Smoothing", &KuwaharaSettings::smoothing, &KuwaharaPatch::smoothing, 0, 10, 0, 1, 1},
}};
void apply_kuwahara_patch(KuwaharaSettings&, const KuwaharaPatch&);
[[nodiscard]] bool valid_kuwahara(const KuwaharaSettings&) noexcept;
} // namespace vecto::core
