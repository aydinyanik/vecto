// GAME-033: sequence attachments (runtime/spec/format.md, sections "SEQN" and "Sequence
// attachments"): validation, the frame a slot shows, and the region placement it draws.

#include "sequence_attachment.hpp"

#include "validate.hpp"
#include "vecto_runtime/instance.hpp"

#include <algorithm>
#include <cmath>
#include <string>
#include <string_view>

namespace vecto_runtime {

namespace {

class SequenceValidator final {
 public:
  SequenceValidator(const Character& character, LoadStatus& status) : character_(character), status_(status) {}

  bool run() {
    return attachments() && sequences() && keys() && features();
  }

 private:
  bool fail(const std::string& message) {
    status_.error = LoadError::invalid_data;
    status_.message = message;
    return false;
  }

  static bool in_range(float value, float minimum, float maximum) noexcept {
    return std::isfinite(value) && value >= minimum && value <= maximum;
  }

  std::string label(std::string_view kind, std::uint32_t index) const {
    return std::string(kind) + " " + std::to_string(index);
  }

  // Sequence attachments use the sequence records in order: the n-th one has data = n,
  // and every sequence record is used exactly once.
  bool attachments() {
    std::uint32_t used = 0;
    for (std::uint32_t index = 0; index < character_.attachment_count(); ++index) {
      const AttachmentRecord attachment = character_.attachment(index);
      if (attachment.kind != static_cast<std::uint32_t>(AttachmentKind::sequence)) {
        continue;
      }
      if (attachment.data != used || used >= character_.sequence_count()) {
        return fail(label("attachment", index) + ": data must be the next unused sequence record");
      }
      ++used;
    }
    if (used != character_.sequence_count()) {
      return fail("SEQN holds sequence records that no attachment uses");
    }
    return true;
  }

  bool sequences() {
    std::uint32_t next_frame = 0;
    for (std::uint32_t index = 0; index < character_.sequence_count(); ++index) {
      const SequenceRecord sequence = character_.sequence(index);
      const std::string where = label("sequence", index);
      if (!std::isfinite(sequence.rotate) || !std::isfinite(sequence.scale_x) || !std::isfinite(sequence.scale_y)) {
        return fail(where + ": rotate, scale_x and scale_y must be finite");
      }
      if (!in_range(sequence.color_r, 0, 1) || !in_range(sequence.color_g, 0, 1) ||
          !in_range(sequence.color_b, 0, 1) || !in_range(sequence.color_a, 0, 1)) {
        return fail(where + ": color channels must be within [0, 1]");
      }
      if (sequence.first_frame != next_frame) {
        return fail(where + ": frames must follow those of the previous sequence");
      }
      if (sequence.frame_count < 1 || sequence.frame_count > kMaximumSequenceFrames) {
        return fail(where + ": a sequence holds 1 to 65535 frames");
      }
      const std::uint64_t end = static_cast<std::uint64_t>(sequence.first_frame) + sequence.frame_count;
      if (end > character_.sequence_frame_count()) {
        return fail(where + ": frames extend past their table");
      }
      if (sequence.setup_frame != kNone && sequence.setup_frame >= sequence.frame_count) {
        return fail(where + ": setup_frame must be one of its frames or none");
      }
      for (std::uint32_t frame = sequence.first_frame; frame < end; ++frame) {
        const SequenceFrameRecord record = character_.sequence_frame(frame);
        const std::string at = where + " frame " + std::to_string(frame - sequence.first_frame);
        if (record.region != kNone && record.region >= character_.region_count()) {
          return fail(at + ": region is not a valid region index");
        }
        if (!std::isfinite(record.x) || !std::isfinite(record.y)) {
          return fail(at + ": x and y must be finite");
        }
      }
      next_frame = static_cast<std::uint32_t>(end);
    }
    if (next_frame != character_.sequence_frame_count()) {
      return fail("SEQN holds frames that no sequence uses");
    }
    return true;
  }

  // sequence_frame keys hold -1 (nothing) or a whole frame index below the largest
  // sequence's frame count.
  bool keys() {
    std::uint32_t largest = 0;
    for (std::uint32_t index = 0; index < character_.sequence_count(); ++index) {
      largest = std::max(largest, character_.sequence(index).frame_count);
    }
    for (std::uint32_t index = 0; index < character_.track_count(); ++index) {
      const TrackRecord track = character_.track(index);
      if (track.channel != static_cast<std::uint32_t>(Channel::sequence_frame)) {
        continue;
      }
      if (largest == 0) {
        return fail(label("track", index) + ": sequence_frame tracks need a sequence attachment");
      }
      for (std::uint32_t key = track.first_key; key < track.first_key + track.key_count; ++key) {
        const float value = character_.key(key).value;
        const bool negative_zero = value == 0.0f && std::signbit(value);
        if (!std::isfinite(value) || value != std::floor(value) || value < -1.0f ||
            value >= static_cast<float>(largest) || negative_zero) {
          return fail(label("track", index) + " key " + std::to_string(key - track.first_key) +
                      ": sequence_frame keys hold a frame index or -1");
        }
      }
      ++frame_tracks_;
    }
    return true;
  }

  bool features() {
    const bool used = character_.sequence_count() > 0 || frame_tracks_ > 0;
    if (used && (character_.required_features() & feature::sequences) == 0) {
      return fail("the file uses feature sequences but does not list it in required_features");
    }
    return true;
  }

  const Character& character_;
  LoadStatus& status_;
  std::uint32_t frame_tracks_ = 0;
};

}  // namespace

bool validate_sequences(const Character& character, LoadStatus& status) {
  return SequenceValidator(character, status).run();
}

std::uint32_t resolve_sequence_frame(const SequenceRecord& sequence, double value) noexcept {
  if (value == kSequenceSetup) {
    return sequence.setup_frame;
  }
  if (!(value >= 0.0)) {
    return kNone;
  }
  const double last = static_cast<double>(sequence.frame_count - 1);
  return static_cast<std::uint32_t>(std::floor(std::min(value, last)));
}

bool sequence_frame_placement(const Character& character, const AttachmentRecord& attachment, std::uint32_t frame,
                              RegionAttachmentRecord& out) noexcept {
  if (frame == kNone) {
    return false;
  }
  const SequenceRecord sequence = character.sequence(attachment.data);
  const SequenceFrameRecord record = character.sequence_frame(sequence.first_frame + frame);
  if (record.region == kNone) {
    return false;
  }
  out = RegionAttachmentRecord{record.region,    record.x,         record.y,         sequence.rotate,
                               sequence.scale_x, sequence.scale_y, sequence.color_r, sequence.color_g,
                               sequence.color_b, sequence.color_a};
  return true;
}

std::uint32_t Instance::shown_sequence_frame(const SlotState& slot, const AttachmentRecord& attachment) const noexcept {
  return resolve_sequence_frame(character_->sequence(attachment.data), slot.sequence_frame);
}

std::uint32_t Instance::sequence_frame(std::uint32_t slot) const noexcept {
  if (slot >= slots_.size()) {
    return kNone;
  }
  const SlotState& state = slots_[slot];
  if (!state.visible || state.attachment == kNone) {
    return kNone;
  }
  const AttachmentRecord attachment = character_->attachment(state.attachment);
  if (attachment.kind != static_cast<std::uint32_t>(AttachmentKind::sequence)) {
    return kNone;
  }
  const std::uint32_t frame = shown_sequence_frame(state, attachment);
  RegionAttachmentRecord placed{};
  return sequence_frame_placement(*character_, attachment, frame, placed) ? frame : kNone;
}

}  // namespace vecto_runtime
