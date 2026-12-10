#include "vecto/core/swirl.hpp"
#include <array>
#include <cmath>

namespace vecto::core {
namespace {
#define VECTO_SWIRL_DESCRIPTOR(MEMBER, DEFAULT, LOW, HIGH, LABEL) \
  SwirlProperty{"swirl." #MEMBER, LABEL, LOW, HIGH, DEFAULT, &SwirlSettings::MEMBER, &SwirlPatch::MEMBER},
constexpr std::array properties{VECTO_SWIRL_PROPERTIES(VECTO_SWIRL_DESCRIPTOR)};
#undef VECTO_SWIRL_DESCRIPTOR
}
std::span<const SwirlProperty> swirl_properties() noexcept { return properties; }
bool valid_swirl(const SwirlSettings& settings) noexcept {
  for (const auto& p : properties) {
    const double value = settings.*p.member;
    if (!std::isfinite(value) || value < p.minimum || value > p.maximum) return false;
  }
  return true;
}
void apply_swirl_patch(SwirlSettings& settings, const SwirlPatch& patch) {
  for (const auto& p : properties)
    if (patch.*p.patch) settings.*p.member = *(patch.*p.patch);
}
std::vector<SplineProfilePoint> default_swirl_remap() {
  // Cubic ease-in/ease-out: flat endpoint tangents, linear distance axis.
  return {{make_uuid_v7(), 0., 1., {}, {1./3., 0.}},
          {make_uuid_v7(), 1., 0., {-1./3., 0.}, {}}};
}
std::string swirl_remap_field(const Uuid& point, std::string_view field) {
  return "swirl.remap.point." + point.text() + "." + std::string(field);
}
} // namespace vecto::core
