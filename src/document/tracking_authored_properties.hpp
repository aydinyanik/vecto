#pragma once
#include "vecto/core/authored_property.hpp"
#include <span>
#include <vector>

namespace vecto::core {
class Document;
struct AnimationSample;
struct AnimationPropertyAddress;
// Motion Tracker track channels, owned by the tracker object (ids[0]: the track):
// tracking.track.*.attach.x / .y (continuous numbers in source pixels, clamped to
// +-kTrackingAttachLimit) and tracking.track.*.enabled (Boolean, Step; excluded frames).
[[nodiscard]] std::span<const AuthoredProperty> tracking_authored_properties() noexcept;
// Applies the sampled track channels (SamplePass::tracking_attach, which every track channel
// uses) with one batched write per tracker: one copy per touched record page and one change
// mark, however many are keyed.
void apply_tracking_track_samples(Document&, const std::vector<AnimationSample>&);
// Whether `address` is a channel of a locked track (attach offset or Enabled: their edits and keys
// are refused everywhere, since Enabled decides which samples consumers see). `enabled` = false
// asks about the attach channels only.
[[nodiscard]] bool tracking_channel_locked(const Document&, const AnimationPropertyAddress&, bool enabled = true);
// The refusal of a locked track's channel keys in the timeline (dope sheet and curve editor).
inline constexpr char kTrackingLockedKeysText[] = "The tracking point is locked — unlock it in the Tracks list to change its keys";
// The refusal of a locked object's keys in the timeline (dope sheet and curve editor).
inline constexpr char kLockedKeysText[] = "The object is locked — unlock it to change its keys";
// Why the timeline refuses to change keys on this channel, or nullptr when it may: a
// locked tracking point, or the object locks every other animation edit obeys
// (animation_component_editable).
[[nodiscard]] const char* timeline_key_lock_text(const Document&, const AnimationPropertyAddress&);
}  // namespace vecto::core
