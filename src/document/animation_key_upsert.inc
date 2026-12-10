AnimationPropertyAddress canonical_color_address(const Document& document,
                                                 const AnimationPropertyAddress& address) {
  // SWATCH-002: a stop of a gradient-linked field is the gradient swatch's stop.
  if (auto stop = linked_gradient_stop_address(document, address)) return std::move(*stop);
  return {address.owner, canonical_color_animation_property(document, address.owner, address.property)};
}

std::optional<TrackKeyRef> Document::upsert_animation_key(
    const Uuid& owner, std::string property, double frame,
    AnimationValue value, AnimationInterpolation interpolation,
    std::optional<Uuid> requested_key, bool check_rendering_colors) {
  // Edit Source sends the edited clip's channels into its source, in source frames.
  if (const auto* clip = animation_clip_source_edit(*this);
      clip && animation_clip_binding_for_target(*clip, owner) && animation_clip_holds_channel(*clip, property))
    return upsert_source_key(*clip, owner, std::move(property), frame, std::move(value), interpolation,
                             std::move(requested_key));
  // A clip playing the channel here would hide the key, so it is refused.
  if (!animation_clip_record_refusal(*this, owner, property, frame).empty()) return std::nullopt;
  if (const auto* layer = animation_layer_record_target(owner, property))
    return upsert_layer_key(*layer, owner, std::move(property), frame, std::move(value), interpolation,
                            std::move(requested_key), true);
  // With a layer selected, what it cannot hold is refused rather than keyed into Base.
  if (!selected_layer_channel_refusal(*this, owner, property).empty()) return std::nullopt;
  return upsert_base_animation_key(owner, std::move(property), frame, std::move(value), interpolation,
                                   std::move(requested_key), check_rendering_colors);
}

std::optional<TrackKeyRef> Document::upsert_stored_animation_key(
    const Uuid& track, double frame, AnimationValue value, AnimationInterpolation interpolation,
    std::optional<Uuid> requested_key) {
  const auto* source = find_container_animation_track(track);
  if (!source) return std::nullopt;
  if (const auto* clip_source = animation_source_holding_track(*this, track)) {
    // Key and curve editors write the stored value, in source frames.
    if (!animation_value_matches(source->value_type, value) || !finite_animation_value(value) || !valid_frame(frame) ||
        !valid_interpolation(interpolation) ||
        (requested_key && (!is_uuid_v7(requested_key->text()) || animation_key_id_in_use(*requested_key))))
      return std::nullopt;
    const auto source_id = clip_source->id;
    auto& tracks = mutable_animation_clip_library().sources;
    auto& held = *std::ranges::find(std::ranges::find(tracks, source_id, &AnimationSource::id)->tracks, track,
                                    &AnimationTrack::id);
    const auto at = std::ranges::find(held.keys, frame, &AnimationKey::frame);
    Uuid key_id;
    if (at != held.keys.end()) {
      key_id = at->id;
      at->value = std::move(value);
      at->interpolation = interpolation;
    } else {
      const auto next = std::ranges::upper_bound(held.keys, frame, {}, &AnimationKey::frame);
      if ((next != held.keys.end() && next->frame - frame < kAnimationKeyFrameGap) ||
          (next != held.keys.begin() && frame - std::prev(next)->frame < kAnimationKeyFrameGap))
        return std::nullopt;
      key_id = requested_key.value_or(make_uuid_v7());
      held.keys.insert(next, AnimationKey{key_id, frame, std::move(value), interpolation});
    }
    mark_object_changed(animation_source_targets(source_id));
    return TrackKeyRef{track, key_id};
  }
  if (const auto* layer = animation_layer_holding_track(track))
    return upsert_layer_key(*layer, source->owner, source->property, frame, std::move(value), interpolation,
                            std::move(requested_key), false);
  return upsert_base_animation_key(source->owner, source->property, frame, std::move(value), interpolation,
                                   std::move(requested_key));
}

std::optional<TrackKeyRef> Document::upsert_layer_key(
    const AnimationLayer& layer, const Uuid& owner, std::string property, double frame,
    AnimationValue value, AnimationInterpolation interpolation,
    std::optional<Uuid> requested_key, bool composed_target) {
  const auto layer_id = layer.id;
  const auto* number = std::get_if<double>(&value);
  if (!number || !std::isfinite(*number) || !valid_frame(frame) || !valid_interpolation(interpolation) ||
      (requested_key && !is_uuid_v7(requested_key->text())))
    return std::nullopt;
  // A key named directly stays editable when the mask silences its channel.
  const auto refusal = composed_target ? animation_layer_channel_refusal(*this, layer, owner, property)
                                       : animation_layer_holdable_refusal(*this, layer, owner, property);
  if (!refusal.empty()) return std::nullopt;
  if (composed_target && !animation_layer_record_refusal(*this, layer, owner, property, frame).empty())
    return std::nullopt;
  const auto type = animatable_property_type(*this, owner, property);
  if (type != std::optional{AnimationValueType::number}) return std::nullopt;
  const auto found_track = std::ranges::find_if(layer.tracks, [&](const AnimationTrack& track) {
    return track.owner == owner && track.property == property;
  });
  const AnimationTrack* existing = found_track == layer.tracks.end() ? nullptr : &*found_track;
  const bool introduced = !existing;
  const bool additive = animation_layer_blend_at(*this, layer, frame) == AnimationLayerBlend::additive;
  const auto solve = animation_layer_solve(*this, layer, owner, property, frame);
  if (!solve) return std::nullopt;
  double stored = *number;
  if (composed_target) {
    // The final result is linear in this layer's sample: it moves by `slope` per unit, so the
    // sample moves by the requested change over the slope. Upper Overrides scale the slope down.
    double current = solve->incoming;
    // A channel new to an Additive layer measures from what arrives (its reference below).
    double measured_from = solve->incoming;
    if (!introduced) {
      const auto sampled = sample_track(*existing, frame);
      const auto* held = sampled ? std::get_if<double>(&*sampled) : nullptr;
      const auto found = std::ranges::find_if(layer.references, [&](const AnimationLayerReference& entry) {
        return entry.owner == owner && entry.property == property;
      });
      if (found == layer.references.end()) return std::nullopt;
      current = held ? *held : (additive ? found->value : solve->incoming);
      measured_from = found->value;
    }
    // Additive Scale moves the result by its ratio, so per unit of sample by the slope over the reference (D12).
    const double slope = additive ? animation_layer_additive_sample_slope(property, solve->slope, measured_from)
                                  : solve->slope;
    if (std::abs(slope) <= 1e-9) return std::nullopt;
    stored = current + (*number - solve->final_value) / slope;
    if (!std::isfinite(stored)) return std::nullopt;
  }
  // The reference is taken once, before the channel's first key: the value arriving at an
  // Additive layer, or the first key on an Override layer, which is what it would measure from
  // if it became Additive.
  std::optional<double> reference;
  if (introduced) reference = additive ? solve->incoming : stored;
  // Everything that can refuse happens before the edit, so a refusal changes nothing.
  Uuid key_id;
  bool replaces = false;
  if (!introduced) {
    const auto at = std::ranges::find(existing->keys, frame, &AnimationKey::frame);
    if (at != existing->keys.end()) {
      replaces = true;
      key_id = at->id;
    } else {
      const auto next = std::ranges::upper_bound(existing->keys, frame, {}, &AnimationKey::frame);
      if ((next != existing->keys.end() && next->frame - frame < kAnimationKeyFrameGap) ||
          (next != existing->keys.begin() && frame - std::prev(next)->frame < kAnimationKeyFrameGap))
        return std::nullopt;
      if (next != existing->keys.begin() && next != existing->keys.end() &&
          (std::prev(next)->procedure || std::prev(next)->departure_procedure)) return std::nullopt;
    }
  }
  if (!replaces) {
    key_id = requested_key.value_or(make_uuid_v7());
    const auto holds_key = [&](const AnimationTrack& entry) {
      return std::ranges::any_of(entry.keys, [&](const AnimationKey& held) { return held.id == key_id; });
    };
    if (std::ranges::any_of(base_animation_tracks(), holds_key)) return std::nullopt;
    for (const auto& other : animation_layers())
      if (std::ranges::any_of(other.tracks, holds_key)) return std::nullopt;
    for (const auto& other : animation_sources())
      if (std::ranges::any_of(other.tracks, holds_key)) return std::nullopt;
  }
  auto& layers = mutable_animation_layers();
  auto& edited = *std::ranges::find(layers, layer_id, &AnimationLayer::id);
  if (reference) {
    edited.references.push_back({owner, property, *reference});
    edited.tracks.push_back({make_uuid_v7(), owner, property, AnimationValueType::number, true, {}});
    // A lone key would hold its offset over the whole timeline. An edit brings this channel in
    // at nothing on the object's nearest Base keys, so the motion around it stays untouched.
    // Override has no value that adds nothing, so it fades with Weight instead.
    if (composed_target && additive) {
      std::optional<double> previous, next;
      for (const auto& base : base_animation_tracks()) {
        if (base.owner != owner || !base.enabled || !base.property.starts_with("transform.")) continue;
        for (const auto& base_key : base.keys) {
          if (base_key.frame < frame - kAnimationKeyFrameGap && (!previous || base_key.frame > *previous))
            previous = base_key.frame;
          if (base_key.frame > frame + kAnimationKeyFrameGap && (!next || base_key.frame < *next))
            next = base_key.frame;
        }
      }
      auto& keys = edited.tracks.back().keys;
      if (previous) keys.push_back({make_uuid_v7(), *previous, *reference, interpolation});
      if (next) keys.push_back({make_uuid_v7(), *next, *reference, interpolation});
    }
  }
  auto& track = *std::ranges::find_if(edited.tracks, [&](const AnimationTrack& entry) {
    return entry.owner == owner && entry.property == property;
  });
  if (replaces) {
    auto& key = *std::ranges::find(track.keys, key_id, &AnimationKey::id);
    key.value = stored;
    key.interpolation = interpolation;
  } else {
    track.keys.push_back({key_id, frame, stored, interpolation});
    std::ranges::sort(track.keys, {}, &AnimationKey::frame);
  }
  mark_object_changed({owner});
  return TrackKeyRef{track.id, key_id};
}

std::optional<TrackKeyRef> Document::upsert_base_animation_key(
    const Uuid& owner, std::string property, double frame,
    AnimationValue value, AnimationInterpolation interpolation,
    std::optional<Uuid> requested_key, bool check_rendering_colors) {
  property = canonical_color_animation_property(*this, owner, std::move(property));
  // Linked owner fields are keyed through their swatch, or after Make Unique.
  if (swatch_linked_field(*this, {owner, property})) return std::nullopt;
  const auto type = animatable_property_type(*this, owner, property);
  if (property == kRopeStretchiness) {
    const auto* number = std::get_if<double>(&value);
    if (!number || *number < 0 || *number > 100) return std::nullopt;
  }
  if (!type || !valid_frame(frame) || !valid_interpolation(interpolation) ||
      !finite_animation_value(value) || !value_matches(*type, value) || !valid_color_component_key(property, value) ||
      !valid_constraint_key(*this,owner,property,value) ||
      !rendering_color_accepted(*this, property, value) ||
      (requested_key && !is_uuid_v7(requested_key->text())))
    return std::nullopt;
  // Copy for sample validation only after the cheap checks pass, and release it
  // before editing so at most one scratch document is alive.
  if (Document validation = *this; !apply_sample(validation, {{}, owner, property, value}))
    return std::nullopt;
  // Edit in place instead of on a whole-document candidate: only the tracks and
  // one text can change, so keep those and restore them on any failure or throw.
  auto previous_tracks = animation_tracks_;  // Shared, so the edit below detaches.
  TextIntent* text = nullptr;
  std::optional<TextIntent> previous_text;
  struct Rollback {
    Document& document; std::shared_ptr<std::vector<AnimationTrack>>& tracks;
    TextIntent*& text; std::optional<TextIntent>& previous; bool armed{true};
    ~Rollback() {
      if (!armed) return;
      document.animation_tracks_ = std::move(tracks);
      document.animation_track_lookup_.reset(false);
      if (text && previous) *text = std::move(*previous);
    }
  } rollback{*this, previous_tracks, text, previous_text};
  if (property.starts_with("text.range.")) {
    text = mutable_find<TextIntent>(owner);
    if (!text) return {};
    previous_text = *text;
    if (!capture_text_property_range(*text, property)) return {};
  }
  auto& tracks = mutable_animation_tracks();
  auto track = std::ranges::find_if(tracks, [&](const auto& item) {
    return item.owner == owner && item.property == property;
  });
  if (track == tracks.end()) {
    tracks.push_back({make_uuid_v7(), owner, std::move(property), *type, true, {}});
    track = std::prev(tracks.end());
  }
  if (track->value_type != *type) return std::nullopt;
  auto key = std::ranges::find(track->keys, frame, &AnimationKey::frame);
  Uuid key_id;
  if (key != track->keys.end()) {
    key_id = key->id;
    key->value = std::move(value);
    key->interpolation = animation_property_requires_step(track->property) || (discrete(*type) &&
            !animation_property_tweens_integers(track->property))
        ? AnimationInterpolation::step : interpolation;
  } else {
    const auto next = std::ranges::upper_bound(track->keys, frame, {}, &AnimationKey::frame);
    if ((next != track->keys.end() && next->frame - frame < kAnimationKeyFrameGap) ||
        (next != track->keys.begin() && frame - std::prev(next)->frame < kAnimationKeyFrameGap)) return {};
    // A new authored key bounds an incoming Spring tail through animation_tail_end.
    if (next != track->keys.begin() && next != track->keys.end() && (std::prev(next)->procedure || std::prev(next)->departure_procedure))
      return {};  // Do not silently truncate a procedural interval through Auto Key.
    key_id = requested_key.value_or(make_uuid_v7());
    for (const auto& existing_track : tracks)
      if (std::ranges::any_of(existing_track.keys,
          [&](const auto& existing) { return existing.id == key_id; }))
        return std::nullopt;
    track->keys.push_back({key_id, frame, std::move(value),
        animation_property_requires_step(track->property) || (discrete(*type) && !animation_property_tweens_integers(track->property))
            ? AnimationInterpolation::step : interpolation});
    std::ranges::sort(track->keys, {}, &AnimationKey::frame);
  }
  const Uuid track_id = track->id;
  if (deformer_target_channel(track->property))
    if (const auto* bend = find_bend(owner);
        bend && !valid_deformer_target_animation(*this, *bend)) return std::nullopt;
  if ((reference_animation_type(*type) || track->property.ends_with(".mask.stage")) && !finite()) return std::nullopt;
  // A 3D color key, whole or one OKLCH channel, keeps the owner's colors in the rendering space.
  if (check_rendering_colors && !rendering_colors_fit(*this, owner, track->property)) return std::nullopt;
  rollback.armed = false;
  const auto& keyed = find_container_animation_track(track_id)->property;
  if (blend_paint_property(keyed)) mark_paint_changed({owner});
  else if (tracking_channel_of_address(keyed)) mark_unrendered_changed({owner}); // tracker channels draw only as the overlay
  else mark_object_changed({owner});
  return TrackKeyRef{track_id, key_id};
}
