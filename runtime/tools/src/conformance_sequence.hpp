#pragma once

// GAME-033: the optional sequence members of a conformance reference ("sequence_slots" and
// each pose's "cels"; see vecto_runtime_tools/conformance.hpp) and their comparison.

#include "json_value.hpp"
#include "vecto_runtime/instance.hpp"
#include "vecto_runtime_tools/conformance.hpp"

#include <span>
#include <string>
#include <vector>

namespace vecto_runtime::tools::sequence_reference {

// A missing member (null pointer) reads as empty.
bool read_sequence_slots(const json::Value* value, std::vector<std::string>& out, std::string& error);
bool read_cels(const json::Value* value, ReferencePose& pose, std::string& error);

// The "sequence_slots" line, or nothing when the reference has no sequence slot.
std::string sequence_slots_text(const Reference& reference);
// The pose's "cels" member with its leading separator, or nothing when the reference has
// no sequence slot.
std::string cels_text(const Reference& reference, const ReferencePose& pose);

// The character's slot index of every reference sequence slot; false (with `error`) when
// a slot is unknown or a pose has another number of "cels" entries.
bool resolve_slots(const Reference& reference, const Character& character, std::vector<std::uint32_t>& slots,
                   std::string& error);

// Compares the frame each sequence slot shows after `instance` posed `expected` with the
// reference's "cels" entries; `pose` names the pose for the first failure.
void compare_cels(const Character& character, const Instance& instance, std::span<const std::uint32_t> slots,
                  const ReferencePose& expected, const std::string& pose, ConformResult& result);

}  // namespace vecto_runtime::tools::sequence_reference
