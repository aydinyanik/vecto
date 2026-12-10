#pragma once
#include <string>
#include <vector>
namespace vecto::core {
struct InstanceOverride;
// An Instance's property overrides as its node record's "overrides" array. Each value
// carries its type, so dormant overrides round-trip; serialization_instance_decode.inc
// reads it back.
[[nodiscard]] std::string encode_instance_overrides(const std::vector<InstanceOverride>&);
} // namespace vecto::core
