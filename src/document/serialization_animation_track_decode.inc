const auto read_animation_track = [&](const Json& encoded_track, AnimationTrack& track,
    std::set<std::string>& track_ids, std::set<std::pair<std::string,std::string>>& track_addresses) -> ActionResult {
    std::string value_type;
    const auto* enabled = encoded_track.member("enabled");
    const auto* keys = encoded_track.member("keys");
    if (encoded_track.kind != Json::Kind::object ||
        !read_string(encoded_track, "id", track.id, error) ||
        !read_string(encoded_track, "owner", track.owner, error) ||
        !read_string(encoded_track, "property", track.property, error) ||
        !read_string(encoded_track, "value_type", value_type, error) ||
        !is_uuid_v7(track.id.text()) || !is_uuid_v7(track.owner.text()) ||
        !track_ids.insert(track.id.text()).second || track.property.empty() ||
        !track_addresses.emplace(track.owner.text(), track.property).second ||
        !expect_kind(enabled, Json::Kind::boolean, "track enabled", error) ||
        !expect_kind(keys, Json::Kind::array, "track keys", error))
      return invalid(error.empty() ? "animation track is invalid" : error);
    const auto parsed_type = parse_animation_value_type(value_type);
    if (!parsed_type) return invalid("animation track value_type is invalid");
    track.value_type = *parsed_type;
    if (track.value_type == AnimationValueType::reference && schema < 92)
      return invalid("reference animation requires schema 92");
    if (track.value_type == AnimationValueType::optional_reference && schema < 94)
      return invalid("optional reference animation requires schema 94");
    track.enabled = enabled->boolean;
    std::string before_mode, after_mode;
    double before_count{}, after_count{};
    if (!read_string(encoded_track, "before", before_mode, error) ||
        !read_string(encoded_track, "after", after_mode, error) ||
        !read_number(encoded_track, "before_repetitions", before_count, error) ||
        !read_number(encoded_track, "after_repetitions", after_count, error))
      return invalid("animation track playback settings are required");
    const auto before = parse_animation_extrapolation(before_mode), after = parse_animation_extrapolation(after_mode);
    if (!before || !after || !std::isfinite(before_count) || !std::isfinite(after_count) ||
        before_count < 0 || before_count > 1000000 || after_count < 0 || after_count > 1000000 ||
        std::floor(before_count) != before_count || std::floor(after_count) != after_count)
      return invalid("animation track playback settings are invalid");
    track.settings = {*before, *after, static_cast<std::uint32_t>(before_count), static_cast<std::uint32_t>(after_count)};
    if (!valid_animation_track_settings(track.value_type, track.settings))
      return invalid("animation track extrapolation is unsupported for its value type");
    if (track.value_type == AnimationValueType::color) {
      std::string route;
      if (schema < 77 || !read_string(encoded_track, "hue_route", route, error))
        return invalid("color animation requires schema 77 and a hue route");
      const auto parsed = parse_color_hue_route(route);
      if (!parsed) return invalid("invalid color animation hue route");
      track.color_hue_route = *parsed;
    }
    std::optional<double> previous;
    for (const auto& encoded_key : keys->array) {
      AnimationKey key;
      double frame{};
      std::string interpolation;
      const auto* value = encoded_key.member("value");
      if (encoded_key.kind != Json::Kind::object ||
          !read_string(encoded_key, "id", key.id, error) ||
          !read_number(encoded_key, "frame", frame, error) ||
          !read_string(encoded_key, "interpolation", interpolation, error) ||
          !is_uuid_v7(key.id.text()) ||
          !track_ids.insert(key.id.text()).second || !std::isfinite(frame) || (schema < 90 && std::floor(frame) != frame) ||
          frame < -1000000000.0 || frame > 1000000000.0 || !value)
        return invalid(error.empty() ? "animation key is invalid" : error);
      key.frame = frame;
      if (previous && key.frame - *previous < kAnimationKeyFrameGap)
        return invalid("animation keys must have unique sorted frames");
      previous = key.frame;
      const auto parsed_interpolation =
          parse_animation_interpolation(interpolation);
      if (!parsed_interpolation)
        return invalid("animation interpolation is invalid");
      key.interpolation = *parsed_interpolation;
      const auto parsed_value = json_animation_value(track.value_type, *value);
      if (!parsed_value) return invalid("animation key value does not match its track type");
      key.value = *parsed_value;
      if ((animation_property_requires_step(track.property)&&key.interpolation!=AnimationInterpolation::step) || !finite_animation_value(key.value) ||
          (!continuous_animation_type(track.value_type) &&
           !animation_property_tweens_integers(track.property) &&
           key.interpolation != AnimationInterpolation::step))
        return invalid("animation key value/interpolation is invalid");
      const auto* tangents = encoded_key.member("tangents");
      std::string mode;
      if (!expect_kind(tangents, Json::Kind::object, "key tangents", error) ||
          !read_string(*tangents, "mode", mode, error) ||
          !read_number(*tangents, "incoming", key.tangents.incoming, error) ||
          !read_number(*tangents, "outgoing", key.tangents.outgoing, error))
        return invalid(error);
      if (mode == "automatic") key.tangents.mode = AnimationTangentMode::automatic;
      else if (mode == "unified") key.tangents.mode = AnimationTangentMode::unified;
      else if (mode == "broken") key.tangents.mode = AnimationTangentMode::broken;
      else return invalid("invalid animation tangent mode");
      if (!read_number(*tangents, "incoming_weight", key.tangents.incoming_weight, error) ||
          !read_number(*tangents, "outgoing_weight", key.tangents.outgoing_weight, error))
        return invalid(error);
      for (const bool incoming : {true, false}) {
        const auto* raw = tangents->member(incoming ? "incoming_control" : "outgoing_control");
        if (!raw) continue;
        Point control;
        if (!expect_kind(raw, Json::Kind::object, "curve control", error) ||
            !read_number(*raw, "x", control.x, error) || !read_number(*raw, "y", control.y, error))
          return invalid(error);
        (incoming ? key.tangents.incoming_control : key.tangents.outgoing_control) = control;
      }
      if (!valid_animation_tangents(key.tangents) ||
          (track.value_type != AnimationValueType::number &&
           key.tangents.mode != AnimationTangentMode::automatic))
        return invalid("invalid animation tangent slopes");
      for (const bool departure : {false, true}) {
        const auto* encoded = encoded_key.member(departure ? "departure_procedure" : "procedure");
        if (!encoded) continue;
        if (departure && schema < 85) return invalid("departure motion requires schema 85");
        AnimationProcedure p;
        std::string family, direction;
        if (schema < 82 || track.value_type != AnimationValueType::number ||
            !expect_kind(encoded, Json::Kind::object, "animation procedure", error) ||
            !read_string(*encoded, "family", family, error) ||
            !read_string(*encoded, "direction", direction, error) ||
            !read_number(*encoded, "departure", p.departure, error) ||
            !read_number(*encoded, "arrival", p.arrival, error) ||
            !read_number(*encoded, "amount", p.amount, error) ||
            !read_number(*encoded, "oscillations", p.oscillations, error))
          return invalid("invalid animation procedure");
        const auto f = parse_motion_family(family);
        const auto d = parse_motion_direction(direction);
        if (!f || !d) return invalid("unknown motion family or direction");
        if (schema < 95 && *d == MotionDirection::out_in)
          return invalid("out_in motion direction requires schema 95");
        if (schema < 87 && (*f == MotionFamily::recoil || *f == MotionFamily::double_hit || *f == MotionFamily::hold_snap))
          return invalid("character motion family requires schema 87");
        p.family = *f; p.direction = *d;
        p.return_crossing = false;  // Schema 82 retains its original endpoint-settled formula.
        if (schema >= 83 &&
            (!read_bool(*encoded, "return_crossing", p.return_crossing, error) ||
             !read_number(*encoded, "peak_time", p.peak_time, error) ||
             !read_number(*encoded, "tail", p.tail, error)))
          return invalid("invalid return-crossing motion settings");
        if (!valid_animation_procedure(p)) return invalid("invalid motion parameters");
        (departure ? key.departure_procedure : key.procedure) = p;
      }
      if (const auto* connection = encoded_key.member("motion_connection")) {
        if (schema < 88 || track.value_type != AnimationValueType::number ||
            !expect_kind(connection, Json::Kind::object, "motion connection", error) ||
            !read_number(*connection, "left", key.motion_connection.left, error) ||
            !read_number(*connection, "right", key.motion_connection.right, error) ||
            !valid_motion_connection(key.motion_connection)) return invalid("invalid motion connection");
      }
      track.keys.push_back(std::move(key));
    }
    if (const auto expected = animatable_property_type(
            decoded, track.owner, track.property);
        expected && *expected != track.value_type)
      return invalid("animation track type does not match its property");
    if (!valid_animation_curve_time(track)) return invalid("animation curve reverses time");
    return {true,{}};
};
