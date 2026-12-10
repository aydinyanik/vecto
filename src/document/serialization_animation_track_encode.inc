void write_animation_track(std::ostream& stream, const AnimationTrack& track) {
    stream << "\n    {\"id\":\"" << escaped(track.id.text())
           << "\",\"owner\":\"" << escaped(track.owner.text())
           << "\",\"property\":\"" << escaped(track.property)
           << "\",\"value_type\":\""
           << animation_value_type_name(track.value_type)
           << "\",\"enabled\":" << (track.enabled ? "true" : "false")
           << (track.value_type == AnimationValueType::color
               ? ",\"hue_route\":\"" + std::string(color_hue_route_name(track.color_hue_route)) + "\"" : "")
           << ",\"before\":\"" << animation_extrapolation_name(track.settings.before)
           << "\",\"after\":\"" << animation_extrapolation_name(track.settings.after)
           << "\",\"before_repetitions\":" << track.settings.before_repetitions
           << ",\"after_repetitions\":" << track.settings.after_repetitions
           << ",\"keys\":[";
    for (std::size_t key_index = 0; key_index < track.keys.size(); ++key_index) {
      const auto& key = track.keys[key_index];
      if (key_index) stream << ',';
      stream << "{\"id\":\"" << escaped(key.id.text())
             << "\",\"frame\":" << decimal(key.frame) << ",\"value\":";
      write_animation_value(stream, track.value_type, key.value);
      stream << ",\"interpolation\":\""
             << animation_interpolation_name(key.interpolation) << "\",\"tangents\":{\"mode\":\""
             << (key.tangents.mode == AnimationTangentMode::automatic ? "automatic" :
                 key.tangents.mode == AnimationTangentMode::unified ? "unified" : "broken")
             << "\",\"incoming\":" << decimal(key.tangents.incoming)
             << ",\"outgoing\":" << decimal(key.tangents.outgoing)
             << ",\"incoming_weight\":" << decimal(key.tangents.incoming_weight)
             << ",\"outgoing_weight\":" << decimal(key.tangents.outgoing_weight);
      const auto write_control = [&](const char* name, const std::optional<Point>& control) {
        if (control) stream << ",\"" << name << "\":{\"x\":" << decimal(control->x)
                            << ",\"y\":" << decimal(control->y) << '}';
      };
      write_control("incoming_control", key.tangents.incoming_control);
      write_control("outgoing_control", key.tangents.outgoing_control);
      stream << '}';
      for (const bool departure : {false, true}) {
        const auto& profile = departure ? key.departure_procedure : key.procedure;
        if (!profile) continue;
        const auto& p = *profile;
        stream << (departure ? ",\"departure_procedure\":{\"family\":\"" : ",\"procedure\":{\"family\":\"") << motion_family_name(p.family)
               << "\",\"direction\":\"" << motion_direction_name(p.direction)
               << "\",\"departure\":" << decimal(p.departure)
               << ",\"arrival\":" << decimal(p.arrival)
               << ",\"amount\":" << decimal(p.amount)
               << ",\"oscillations\":" << decimal(p.oscillations)
               << ",\"return_crossing\":" << (p.return_crossing ? "true" : "false")
               << ",\"peak_time\":" << decimal(p.peak_time)
               << ",\"tail\":" << decimal(p.tail) << '}';
      }
      if (key.motion_connection != AnimationMotionConnection{})
        stream << ",\"motion_connection\":{\"left\":" << decimal(key.motion_connection.left)
               << ",\"right\":" << decimal(key.motion_connection.right) << '}';
      stream << '}';
    }
    stream << "]}";
}
