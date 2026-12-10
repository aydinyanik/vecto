#include "vecto/core/document_intents.hpp"

#include <cmath>

namespace vecto::core {

unsigned growth_kind_mask(GenerateModifierKind kind) noexcept {
  switch (kind) {
    case GenerateModifierKind::minimum_spanning_tree: return 1;
    case GenerateModifierKind::shortest_path: return 2;
    case GenerateModifierKind::space_colonization: return 4;
    case GenerateModifierKind::diffusion_limited_aggregation: return 8;
    case GenerateModifierKind::differential_growth: return 16;
    case GenerateModifierKind::physarum: return 32;
    case GenerateModifierKind::eden_growth: return 64;
    default: return 0;
  }
}

bool is_growth_kind(GenerateModifierKind kind) noexcept { return growth_kind_mask(kind) != 0; }

bool valid_growth_intent(const GrowthIntent& value) noexcept {
#define VECTO_GROWTH_NUMBER(M, L, S, LOW, HIGH, D, I, F, K) \
  if (!std::isfinite(value.M) || value.M < LOW || value.M > HIGH || (I && std::floor(value.M) != value.M)) return false;
#define VECTO_GROWTH_BOOL(M, L, S, D, K)
#include "vecto/core/growth_properties.inc"
#undef VECTO_GROWTH_NUMBER
#undef VECTO_GROWTH_BOOL
  return true;
}

bool growth_property_eligible(GenerateModifierKind kind, std::string_view property) noexcept {
  const auto mask = growth_kind_mask(kind);
#define VECTO_GROWTH_NUMBER(M, L, S, LOW, HIGH, D, I, F, K) if (property == "growth." #M) return (mask & K) != 0;
#define VECTO_GROWTH_BOOL(M, L, S, D, K) if (property == "growth." #M) return (mask & K) != 0;
#include "vecto/core/growth_properties.inc"
#undef VECTO_GROWTH_NUMBER
#undef VECTO_GROWTH_BOOL
  return false;
}

std::string_view growth_property_section(std::string_view property) noexcept {
#define VECTO_GROWTH_NUMBER(M, L, S, LOW, HIGH, D, I, F, K) if (property == "growth." #M) return S;
#define VECTO_GROWTH_BOOL(M, L, S, D, K) if (property == "growth." #M) return S;
#include "vecto/core/growth_properties.inc"
#undef VECTO_GROWTH_NUMBER
#undef VECTO_GROWTH_BOOL
  return {};
}

} // namespace vecto::core
