#pragma once
#include "vecto/core/document.hpp"
namespace vecto::core {
// Shared by vector evaluation and sample-accurate editorial audio mapping.
[[nodiscard]] double composition_elapsed_seconds(const Document&, const Uuid& placement,
    double in_seconds, double parent_seconds, double base_speed);
}
