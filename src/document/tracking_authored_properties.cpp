#include "tracking_authored_properties.hpp"
#include "vecto/core/animation.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/motion_tracking.hpp"
#include "vecto/core/motion_tracking_family.hpp"
#include "vecto/core/spatial.hpp"
#include <algorithm>
#include <charconv>

namespace vecto::core {
namespace {
constexpr TrackingChannel kAttachX = TrackingChannel::attach_x, kAttachY = TrackingChannel::attach_y,
    kEnabled = TrackingChannel::enabled;
const PointTrackIntent* track_of(const PropertyBinding& binding, const Document& document, const Uuid& owner) noexcept {
  const auto* tracker = document.motion_tracking.find(owner);
  return tracker ? tracker->points.find(binding.ids[0]) : nullptr;
}
template <int Axis>
constexpr AuthoredProperty attach(std::string_view id) {
  AuthoredProperty property{id, AnimationValueType::number, -kTrackingAttachLimit, kTrackingAttachLimit, true};
  property.read = [](const PropertyBinding& binding, const Document& document, const Uuid& owner) noexcept -> std::optional<AnimationValue> {
    const auto* point = track_of(binding, document, owner);
    if (!point) return std::nullopt;
    return Axis ? point->attach.y : point->attach.x;
  };
  property.write = [](const PropertyBinding& binding, Document& document, const Uuid& owner, const AnimationValue& value) {
    return document.motion_tracking.set_channel(owner, binding.ids[0], Axis ? kAttachY : kAttachX, std::get<double>(value));
  };
  property.pass = SamplePass::tracking_attach;
  property.context = Axis ? &kAttachY : &kAttachX;
  return property;
}
constexpr AuthoredProperty enabled(std::string_view id) {
  AuthoredProperty property{id, AnimationValueType::boolean};
  property.step = true;
  property.read = [](const PropertyBinding& binding, const Document& document, const Uuid& owner) noexcept -> std::optional<AnimationValue> {
    const auto* point = track_of(binding, document, owner);
    if (!point) return std::nullopt;
    return point->enabled;
  };
  property.write = [](const PropertyBinding& binding, Document& document, const Uuid& owner, const AnimationValue& value) {
    return document.motion_tracking.set_channel(owner, binding.ids[0], kEnabled, std::get<bool>(value) ? 1. : 0.);
  };
  property.pass = SamplePass::tracking_attach;
  property.context = &kEnabled;
  return property;
}
constexpr AuthoredProperty kTrackingProperties[]{
    attach<0>("tracking.track.*.attach.x"),
    attach<1>("tracking.track.*.attach.y"),
    enabled("tracking.track.*.enabled"),
};
}  // namespace
std::span<const AuthoredProperty> tracking_authored_properties() noexcept { return kTrackingProperties; }
void apply_tracking_track_samples(Document& document, const std::vector<AnimationSample>& samples) {
  std::vector<std::pair<Uuid, std::vector<TrackingChannelValue>>> owners; // samples keep track order; few trackers
  for (const auto& sample : samples) {
    if (!sample.binding || sample.binding.property->pass != SamplePass::tracking_attach) continue;
    const auto& property = *sample.binding.property;
    if (!property.accepts(sample.value)) continue;
    const auto channel = *static_cast<const TrackingChannel*>(property.context);
    double value{};
    if (const auto* flag = std::get_if<bool>(&sample.value)) value = *flag ? 1 : 0;
    else if (const auto* number = std::get_if<double>(&sample.value)) value = std::clamp(*number, property.minimum, property.maximum);
    else continue;
    auto owner = std::ranges::find(owners, sample.owner, &std::pair<Uuid, std::vector<TrackingChannelValue>>::first);
    if (owner == owners.end()) owner = owners.insert(owners.end(), {sample.owner, {}});
    owner->second.push_back({sample.binding.ids[0], channel, value});
  }
  for (const auto& [owner, values] : owners) (void)document.motion_tracking.set_channels(owner, values);
}
bool tracking_channel_locked(const Document& document, const AnimationPropertyAddress& address, bool enabled) {
  if (!address.property.starts_with(kTrackingTrackPrefix)) return false;
  const auto channel = tracking_channel_of_address(address.property);
  if (!channel || (channel->second == TrackingChannel::enabled && !enabled)) return false;
  const auto* tracker = document.motion_tracking.find(address.owner);
  const auto* point = tracker ? tracker->points.find(channel->first) : nullptr;
  return point && point->locked;
}
const char* timeline_key_lock_text(const Document& document, const AnimationPropertyAddress& address) {
  if (tracking_channel_locked(document, address, true)) return kTrackingLockedKeysText;
  if (!animation_component_editable(document, address)) return kLockedKeysText;
  // A Transform lock refuses transform and 3D placement edits, as in the inspector.
  if ((address.property.starts_with("transform.") || spatial_property(address.property)) &&
      document.effective_lock(address.owner, LockScope::transform))
    return kLockedKeysText;
  return nullptr;
}
std::string tracking_channel_address(Uuid track, TrackingChannel channel) {
  const char* member = channel == TrackingChannel::enabled ? ".enabled" : channel == TrackingChannel::attach_y ? ".attach.y" : ".attach.x";
  return std::string(kTrackingTrackPrefix) + track.text() + member;
}
std::optional<std::pair<Uuid, TrackingChannel>> tracking_channel_of_address(std::string_view address) {
  if (!address.starts_with(kTrackingTrackPrefix)) return std::nullopt;
  address.remove_prefix(kTrackingTrackPrefix.size());
  const auto dot = address.find('.');
  if (dot == std::string_view::npos || !is_uuid_v7(address.substr(0, dot))) return std::nullopt;
  const auto member = address.substr(dot);
  const auto channel = member == ".attach.x" ? std::optional{TrackingChannel::attach_x} :
      member == ".attach.y" ? std::optional{TrackingChannel::attach_y} :
      member == ".enabled" ? std::optional{TrackingChannel::enabled} : std::nullopt;
  if (!channel) return std::nullopt;
  return std::pair{Uuid{address.substr(0, dot)}, *channel};
}
std::string tracking_attach_address(Uuid track, int axis) {
  return tracking_channel_address(track, axis ? TrackingChannel::attach_y : TrackingChannel::attach_x);
}
std::optional<std::pair<Uuid, int>> tracking_attach_of_address(std::string_view address) {
  const auto channel = tracking_channel_of_address(address);
  if (!channel || channel->second == TrackingChannel::enabled) return std::nullopt;
  return std::pair{channel->first, channel->second == TrackingChannel::attach_y ? 1 : 0};
}
}  // namespace vecto::core
