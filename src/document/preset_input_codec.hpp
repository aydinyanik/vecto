#pragma once
#include "vecto/core/preset_input_binding.hpp"
#include <iosfwd>
namespace vecto::core {
struct Json;
void encode_preset_inputs(std::ostream&, const std::vector<PresetPlacement>&);
[[nodiscard]] bool decode_preset_inputs(const Json*, std::vector<PresetPlacement>&);
}
