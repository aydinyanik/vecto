#pragma once
#include "vecto/otio/editorial.hpp"
#include <opentimelineio/clip.h>
#include <opentimelineio/externalReference.h>
#include <opentimelineio/freezeFrame.h>
#include <opentimelineio/imageSequenceReference.h>
#include <opentimelineio/missingReference.h>
#include <opentimelineio/gap.h>
#include <opentimelineio/marker.h>
#include <opentimelineio/timeline.h>
#include <opentimelineio/track.h>
#include <stdexcept>

namespace vecto::otio::detail {
namespace sdk = opentimelineio::OPENTIMELINEIO_VERSION;
template<class T> using Hold = sdk::SerializableObject::Retainer<T>;
inline void checked(const sdk::ErrorStatus& error) {
  if (sdk::is_error(error)) throw std::runtime_error("OTIO: " + error.details);
}
inline core::EditorialTime time(sdk::RationalTime t) {
  const core::EditorialTime value{t.value(), t.rate()};
  if (!core::valid_editorial_time(value)) throw std::runtime_error("OTIO time exceeds supported limits");
  return value;
}
inline sdk::RationalTime time(core::EditorialTime t) { return sdk::RationalTime(t.value, t.rate); }
inline sdk::RationalTime seconds(double value, double rate) { return sdk::RationalTime(value * rate, rate); }
inline sdk::AnyDictionary metadata(const core::Uuid& id) {
  return {{"vecto", sdk::AnyDictionary{{"editorial_version", std::int64_t{1}}, {"id", id.text()}}}};
}
inline std::vector<core::EditorialMarker> markers(const sdk::Item& source) {
  if (source.markers().size() > 10000) throw std::runtime_error("Too many OTIO markers");
  std::vector<core::EditorialMarker> result;
  for (const auto& marker : source.markers()) {
    if (!marker) throw std::runtime_error("Invalid OTIO marker");
    core::EditorialMarker value;
    value.name = marker->name(); value.color = marker->color();
    value.start = time(marker->marked_range().start_time()); value.duration = time(marker->marked_range().duration());
    result.push_back(std::move(value));
  }
  if (!core::valid_editorial_markers(result)) throw std::runtime_error("Invalid OTIO markers");
  return result;
}
inline void markers(sdk::Item& target, const std::vector<core::EditorialMarker>& source) {
  for (const auto& marker : source)
    target.markers().emplace_back(new sdk::Marker(marker.name,
        sdk::TimeRange(time(marker.start), time(marker.duration)), marker.color, metadata(marker.id)));
}
inline std::string utf8(const std::filesystem::path& path) {
  const auto text = path.u8string(); return {reinterpret_cast<const char*>(text.data()), text.size()};
}
} // namespace vecto::otio::detail
