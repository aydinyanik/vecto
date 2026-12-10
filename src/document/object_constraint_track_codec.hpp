#pragma once
// Track constraint targets (motion-tracking.md 6.2): persistence and copy remap of
// ConstraintTarget::track, kept out of the shared constraint codec.
#include "vecto/core/document_value_types.hpp"

#include <cstdint>
#include <iosfwd>

namespace vecto::core {
struct ConstraintTarget;
struct Json;
enum class ObjectConstraintKind : std::uint8_t;

// Appends ",\"track\":{\"id\":…,\"x\":…,\"y\":…}" when the target follows a track.
void encode_constraint_track(std::ostream&, const ConstraintTarget&);
// Reads the optional "track" member of an encoded target; false when it is malformed or
// appears on another kind. A track the tracker no longer holds stays (a broken reference).
[[nodiscard]] bool decode_constraint_track(const Json& encoded_target, ObjectConstraintKind, ConstraintTarget&);
}  // namespace vecto::core
