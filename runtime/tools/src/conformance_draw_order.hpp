#pragma once

// GAME-035: the optional "slot_order" pose member of a conformance reference (see
// vecto_runtime_tools/conformance.hpp) and its comparison.

#include "json_value.hpp"
#include "vecto_runtime/instance.hpp"
#include "vecto_runtime_tools/conformance.hpp"

#include <span>
#include <string>

namespace vecto_runtime::tools::draw_order_reference {

// A missing member (null pointer) reads as empty.
bool read_slot_order(const json::Value* value, ReferencePose& pose, std::string& error);
// The pose's "slot_order" member with its leading separator, or nothing when it is empty.
std::string slot_order_text(const ReferencePose& pose);
// Compares the runtime's slot order after `instance` posed `expected` with the reference's
// (`slots` maps reference slot rows to the character's slots); exact.
void compare_slot_order(const Instance& instance, std::span<const std::uint32_t> slots, const ReferencePose& expected,
                        const std::string& pose, ConformResult& result);

}  // namespace vecto_runtime::tools::draw_order_reference
