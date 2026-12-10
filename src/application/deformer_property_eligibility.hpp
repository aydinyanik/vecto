#pragma once

#include "vecto/core/document.hpp"

namespace vecto::core {

// Inspector ownership of deformer properties; node graphs reuse it for generic modifier nodes.
[[nodiscard]] bool deformer_property_eligible(const BendIntent& bend, std::string_view property) noexcept;

}  // namespace vecto::core
