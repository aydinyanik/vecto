#pragma once
// ICC-004 saved soft-proof setup: document view configuration persisted with the
// document (never evaluated, rendered into artwork, or exported). The printer
// profile is a document ICC resource ("icc:<sha256>"). A reference whose resource
// is missing keeps its digest with no bytes and stays visibly unresolved. Not
// animatable: proof setup is view configuration, not authored artwork.
#include "vecto/core/icc_profile_resource.hpp"

#include <cstdint>

namespace vecto::core {
// Working -> printer rendering intent (the production conversion intent). The
// printer -> display stage is chosen by the simulation flags, not by this value.
enum class ProofIntent : std::uint8_t { perceptual, relative_colorimetric, saturation, absolute_colorimetric };

struct ProofSetup final {
  IccProfileRef profile;  // Empty: no printer profile chosen.
  ProofIntent intent{ProofIntent::relative_colorimetric};
  bool simulate_paper{};  // Absolute colorimetric paper white (implies ink black).
  bool simulate_ink{};    // Ink black without black-point compensation.
  friend bool operator==(const ProofSetup&, const ProofSetup&) = default;
};
[[nodiscard]] inline bool valid_proof_setup(const ProofSetup& setup) noexcept {
  if (setup.intent > ProofIntent::absolute_colorimetric) return false;
  if (!setup.profile) return true;
  return valid_icc_reference(setup.profile);
}
}  // namespace vecto::core
