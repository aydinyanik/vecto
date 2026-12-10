#pragma once

// GAME-033: sequence attachments (runtime/spec/format.md, sections "SEQN" and "Sequence
// attachments"). A sequence is a list of frames, each one region placed in the slot
// node's frame; the slot's sequence_frame channel chooses the frame.

#include "vecto_runtime/character.hpp"

namespace vecto_runtime {

// The slot's sequence_frame value before any track sets it: the shown sequence's own
// setup frame. Keys hold -1 (nothing) or a frame index, never this value.
inline constexpr double kSequenceSetup = -2.0;

// The frame a sequence shows for a sampled sequence_frame value: its setup frame for
// kSequenceSetup, kNone (nothing) below 0, otherwise the whole part of the value, at most
// the last frame.
std::uint32_t resolve_sequence_frame(const SequenceRecord& sequence, double value) noexcept;

// The region attachment that frame `frame` of the sequence attachment draws as. False
// when `frame` is kNone or the frame has no region (it draws nothing).
bool sequence_frame_placement(const Character& character, const AttachmentRecord& attachment, std::uint32_t frame,
                              RegionAttachmentRecord& out) noexcept;

}  // namespace vecto_runtime
