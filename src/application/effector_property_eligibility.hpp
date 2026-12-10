#pragma once

#include "vecto/core/document.hpp"

namespace vecto::core {

// Inspector ownership of effector properties; node graphs reuse it for Effector nodes.
// Scalar noise settings belong to the Noise (shader) Effector.
[[nodiscard]] bool effector_property_eligible(const EffectorIntent& effector, std::string_view property) noexcept;

}  // namespace vecto::core
