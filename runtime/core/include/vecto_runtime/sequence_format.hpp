#pragma once

// GAME-033: records of the SEQN chunk (runtime/spec/format.md, section "SEQN"). Like
// format.hpp, every record is a flat sequence of 4-byte little-endian fields; field order
// and sizes are normative.

#include <cstdint>

namespace vecto_runtime {

// Largest frame count of one sequence attachment.
inline constexpr std::uint32_t kMaximumSequenceFrames = 65535;

// SEQN table 0: one record per sequence attachment, in the order of the sequence
// attachments. Rotation, scale and color are shared by every frame.
struct SequenceRecord {
  float rotate;  // degrees
  float scale_x;
  float scale_y;
  float color_r;
  float color_g;
  float color_b;
  float color_a;
  std::uint32_t setup_frame;  // frame shown at rest, or kNone: nothing at rest
  std::uint32_t first_frame;
  std::uint32_t frame_count;
};

// SEQN table 1: one frame of a sequence: the region it shows (or kNone: nothing) and
// where, in the slot node's frame.
struct SequenceFrameRecord {
  std::uint32_t region;  // ref region
  float x;
  float y;
};

static_assert(sizeof(SequenceRecord) == 40);
static_assert(sizeof(SequenceFrameRecord) == 12);

}  // namespace vecto_runtime
