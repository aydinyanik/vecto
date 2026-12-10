// Included in effect_document.cpp's anonymous namespace.
bool valid_echo_profile(const std::vector<SplineProfilePoint>& points,
                        std::size_t channel) {
  if (channel >= 3) return false;
  const double low = channel == 1 ? -180.0 : 0.0;
  const double span = channel == 1 ? 360.0 : channel == 2 ? 2.0 : 1.0;
  auto normalized = points;
  std::unordered_set<std::string> ids;
  for (auto& p : normalized) {
    if (!ids.insert(p.id.text()).second) return false;
    p.value = (p.value - low) / span;
    p.in_handle.y /= span;
    p.out_handle.y /= span;
  }
  return valid_curve(normalized);
}

bool valid_echo(const EffectEntry& e) {
  if (echo_content_name(e.echo_content).empty()) return false;
  if (!is_finite(e.echo_interval) || e.echo_interval < 0.01 || e.echo_interval > 10000 ||
      e.echo_copies < 0 || e.echo_copies > 128 ||
      !is_finite(e.echo_spacing) || e.echo_spacing < 0.1 || e.echo_spacing > 1.0e6 ||
      !is_finite(e.echo_max_distance) || e.echo_max_distance < 0 || e.echo_max_distance > 1.0e6)
    return false;
  if (e.type == EffectType::echo)
    for (std::size_t i = 0; i < 3; ++i)
      if (!valid_echo_profile(e.echo_profiles[i], i)) return false;
  return true;
}

bool has_echo_edit(const EffectProperties& p) {
  bool present = p.echo_profile.has_value();
#define ECHO_FIELD(M) present = present || p.M.has_value();
#include "vecto/core/echo_fields.inc"
#undef ECHO_FIELD
  return present;
}

bool prepare_echo_profile(EffectEntry& e, const EchoProfileProperties& p,
                          const EffectEntry* source) {
  if (e.type != EffectType::echo || !source || source->type != EffectType::echo ||
      !valid_echo_profile(p.points, p.channel)) return false;
  auto& destination = e.echo_profiles[p.channel];
  const auto& original = source->echo_profiles[p.channel];
  auto next = p.points;
  if (e.id != source->id) {
    for (auto& point : next) {
      const auto at = std::ranges::find(original, point.id, &SplineProfilePoint::id);
      const auto ordinal = static_cast<std::size_t>(at - original.begin());
      if (at != original.end() && ordinal == 0) point.id = destination.front().id;
      else if (at != original.end() && ordinal + 1 == original.size()) point.id = destination.back().id;
      else if (at != original.end() && ordinal + 1 < destination.size()) point.id = destination[ordinal].id;
      else point.id = make_uuid_v7();
    }
  }
  destination = std::move(next);
  return true;
}
