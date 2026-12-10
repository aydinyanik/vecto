#pragma once
#include "vecto/core/field_layers.hpp"
#include "vecto/core/field_echo.hpp"

namespace vecto::core {
// History frames an Echo stack needs (the evaluation context supplies the authored tracks).
inline std::size_t field_echo_history_frames(const std::vector<FieldAssignment>& layers,
                                            std::span<const AnimationTrack> tracks) {
  std::size_t result{};
  for (const auto& layer : layers) if (layer.kind == FieldLayerKind::echo) {
    auto maximum = layer;
    bool trail = layer.echo_response != FieldEchoResponse::spring;
    bool spring = layer.echo_response != FieldEchoResponse::trail;
    const auto prefix = field_layer_property(layer.id, "");
    for (const auto& track : tracks) if (track.enabled && track.property.find(prefix) != std::string::npos)
      for (const auto& key : track.keys) {
        if (track.property.ends_with(".enabled"))
          if (const auto* value = std::get_if<bool>(&key.value)) maximum.enabled |= *value;
        if (const auto* value = std::get_if<std::int64_t>(&key.value)) {
          if (track.property.ends_with(".echo_frames")) maximum.echo_frames = std::max(maximum.echo_frames, *value);
          if (track.property.ends_with(".echo_response")) { trail |= *value != 1; spring |= *value != 0; }
        }
        if (const auto* value = std::get_if<double>(&key.value)) {
          if (track.property.ends_with(".echo_spring")) maximum.echo_spring = std::max(maximum.echo_spring, *value);
          if (track.property.ends_with(".echo_damping")) maximum.echo_damping = std::min(maximum.echo_damping, *value);
        }
      }
    // A bypassed Echo has no temporal dependency. Keep support for animated
    // enables: a later Echo can still consume this layer's enabled past samples.
    if (!maximum.enabled) continue;
    maximum.echo_response = trail && spring ? FieldEchoResponse::trail_spring : spring ? FieldEchoResponse::spring : FieldEchoResponse::trail;
    result += field_echo_coefficients(maximum).history_frames();
  }
  return result;
}
} // namespace vecto::core
