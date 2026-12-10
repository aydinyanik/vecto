#pragma once

// GAME-032: records of the SKNS chunk (runtime/spec/format.md, section 22 "Skins") and the
// numbers this slice adds to other chunks: the skin track kind and its channel. Like
// format.hpp, every record is a flat sequence of 4-byte little-endian fields; field order and
// sizes are normative.
//
// A skin names, for some slots that hold a sequence attachment, the frame (drawing) the slot
// shows while the skin is on. "Skin" here is the outfit; the WGHT skins of GAME-010 (bone
// weights) are unrelated and keep their names (Character::skin).

#include "vecto_runtime/format.hpp"

#include <cstdint>

namespace vecto_runtime {

namespace tag {
inline constexpr std::uint32_t skns = make_tag('S', 'K', 'N', 'S');
}  // namespace tag

// ACTN track target kind of an Active Skin track; its target is always 0 (the character).
inline constexpr std::uint32_t kSkinTargetKind = 3;
// The channel of an Active Skin track: a skin index, or -1 for no skin; step only.
inline constexpr std::uint32_t kSkinChannelActive = 24;

// SKNS table 0: one record per skin, in the order the author made them.
struct SkinSetRecord {
  std::uint32_t id;           // str
  std::uint32_t name;         // str
  std::uint32_t first_entry;  // entries of skin n directly follow those of skin n - 1
  std::uint32_t entry_count;
  std::uint32_t setup;  // bool32: the skin the character starts with (at most one)
};

// SKNS table 1: one slot of a skin and the frame of the slot's sequence attachment it shows
// (kNone: the slot shows nothing).
struct SkinEntryRecord {
  std::uint32_t slot;   // ref slot
  std::uint32_t frame;  // frame index, or kNone
};

static_assert(sizeof(SkinSetRecord) == 20);
static_assert(sizeof(SkinEntryRecord) == 8);

}  // namespace vecto_runtime
