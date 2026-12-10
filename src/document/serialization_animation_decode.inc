#include "serialization_animation_track_decode.inc"
const auto* timeline = root.member("timeline");
double start{}, end{};
if (!expect_kind(timeline, Json::Kind::object, "timeline", error) ||
    !read_number(*timeline, "fps", decoded.timeline_.fps, error) ||
    !read_number(*timeline, "start", start, error) ||
    !read_number(*timeline, "end", end, error) ||
    decoded.timeline_.fps <= 0.0 || decoded.timeline_.fps > 1000.0 ||
    std::floor(start) != start || std::floor(end) != end ||
    start < -1000000000.0 || start > 1000000000.0 ||
    end < -1000000000.0 || end > 1000000000.0 || start > end)
  return invalid(error.empty() ? "timeline range is invalid" : error);
if ((schema >= 91 || timeline->member("shutter_angle")) &&
    !read_number(*timeline, "shutter_angle", decoded.timeline_.shutter_angle, error)) return invalid(error);
decoded.timeline_.playback_start = static_cast<std::int32_t>(start);
decoded.timeline_.playback_end = static_cast<std::int32_t>(end);
// Layers first: their ids own the control channels decoded below.
if (const auto* layers = root.member("animation_layers")) {
  if (!expect_kind(layers, Json::Kind::array, "animation_layers", error)) return invalid(error);
  for (const auto& encoded : layers->array) {
    AnimationLayer layer;
    std::string blend;
    const auto* enabled = encoded.member("enabled");
    const auto* mask = encoded.member("mask");
    const auto* references = encoded.member("references");
    const auto* layer_tracks = encoded.member("tracks");
    if (encoded.kind != Json::Kind::object ||
        !read_string(encoded, "id", layer.id, error) ||
        !read_string(encoded, "root", layer.root, error) ||
        !read_string(encoded, "name", layer.name, error) ||
        !read_string(encoded, "blend", blend, error) ||
        !read_number(encoded, "weight", layer.weight, error) ||
        !parse_animation_layer_blend(blend) ||
        !is_uuid_v7(layer.id.text()) || !identities.insert(layer.id.text()).second ||
        !expect_kind(enabled, Json::Kind::boolean, "layer enabled", error) ||
        !expect_kind(mask, Json::Kind::array, "layer mask", error) ||
        !expect_kind(references, Json::Kind::array, "layer references", error) ||
        !expect_kind(layer_tracks, Json::Kind::array, "layer tracks", error))
      return invalid(error.empty() ? "animation layer is invalid" : error);
    layer.enabled = enabled->boolean;
    layer.blend = *parse_animation_layer_blend(blend);
    for (const auto& encoded_entry : mask->array) {
      AnimationLayerMaskEntry entry;
      const auto* children = encoded_entry.member("children");
      double families = 0.0;
      if (encoded_entry.kind != Json::Kind::object ||
          !read_string(encoded_entry, "owner", entry.owner, error) ||
          !expect_kind(children, Json::Kind::boolean, "layer mask children", error) ||
          !read_number(encoded_entry, "families", families, error) ||
          families < 1.0 || families > kAnimationLayerAllFamilies || std::floor(families) != families)
        return invalid(error.empty() ? "animation layer mask is invalid" : error);
      entry.children = children->boolean;
      entry.families = static_cast<std::uint8_t>(families);
      layer.mask.push_back(std::move(entry));
    }
    for (const auto& encoded_reference : references->array) {
      AnimationLayerReference reference;
      if (encoded_reference.kind != Json::Kind::object ||
          !read_string(encoded_reference, "owner", reference.owner, error) ||
          !read_string(encoded_reference, "property", reference.property, error) ||
          !read_number(encoded_reference, "value", reference.value, error))
        return invalid(error.empty() ? "animation layer reference is invalid" : error);
      layer.references.push_back(std::move(reference));
    }
    std::set<std::pair<std::string, std::string>> layer_addresses;
    for (const auto& encoded_track : layer_tracks->array) {
      AnimationTrack track;
      const auto result = read_animation_track(encoded_track, track, identities, layer_addresses);
      if (!result.ok) return result;
      layer.tracks.push_back(std::move(track));
    }
    decoded.mutable_animation_layers().push_back(std::move(layer));
  }
}
// Clips before Base tracks: their ids own the clip control channels decoded below.
if (const auto* clips = root.member("animation_clips")) {
  const auto* sources = clips->member("sources");
  const auto* placed = clips->member("clips");
  if (!expect_kind(clips, Json::Kind::object, "animation_clips", error) ||
      !expect_kind(sources, Json::Kind::array, "animation clip sources", error) ||
      !expect_kind(placed, Json::Kind::array, "animation clips", error))
    return invalid(error);
  std::vector<Uuid> sources_without_character;
  for (const auto& encoded : sources->array) {
    AnimationSource source;
    const auto* references = encoded.member("references");
    const auto* source_tracks = encoded.member("tracks");
    if (encoded.kind != Json::Kind::object || !read_string(encoded, "id", source.id, error) ||
        !read_string(encoded, "name", source.name, error) ||
        !read_number(encoded, "capture_fps", source.capture_fps, error) ||
        !read_number(encoded, "range_start", source.range_start, error) ||
        !read_number(encoded, "range_end", source.range_end, error) ||
        !is_uuid_v7(source.id.text()) || !identities.insert(source.id.text()).second ||
        !expect_kind(references, Json::Kind::array, "source references", error) ||
        !expect_kind(source_tracks, Json::Kind::array, "source tracks", error))
      return invalid(error.empty() ? "animation clip source is invalid" : error);
    for (const auto& encoded_reference : references->array) {
      AnimationLayerReference reference;
      if (encoded_reference.kind != Json::Kind::object ||
          !read_string(encoded_reference, "owner", reference.owner, error) ||
          !read_string(encoded_reference, "property", reference.property, error) ||
          !read_number(encoded_reference, "value", reference.value, error))
        return invalid(error.empty() ? "animation clip source reference is invalid" : error);
      source.references.push_back(std::move(reference));
    }
    std::set<std::pair<std::string, std::string>> source_addresses;
    for (const auto& encoded_track : source_tracks->array) {
      AnimationTrack track;
      const auto result = read_animation_track(encoded_track, track, identities, source_addresses);
      if (!result.ok) return result;
      source.tracks.push_back(std::move(track));
    }
    // Drawing Layer exposures in source frames; absent when the source carries none.
    if (const auto* sheets = encoded.member("sheets")) {
      if (!expect_kind(sheets, Json::Kind::array, "source sheets", error)) return invalid(error);
      for (const auto& encoded_sheet : sheets->array) {
        AnimationSourceSheet sheet;
        const auto* exposures = encoded_sheet.member("exposures");
        if (encoded_sheet.kind != Json::Kind::object || !read_string(encoded_sheet, "layer", sheet.layer, error) ||
            !exposures || exposures->kind != Json::Kind::array || exposures->array.size() > kMaximumDrawingExposures)
          return invalid(error.empty() ? "animation clip source sheet is invalid" : error);
        for (const auto& entry : exposures->array) {
          auto exposure = read_drawing_exposure(entry);
          if (!exposure) return invalid("animation clip source exposure is invalid");
          sheet.exposures.push_back(std::move(*exposure));
        }
        source.sheets.push_back(std::move(sheet));
      }
    }
    // Action metadata (GAME-003): null is no character; a file from before Actions has no member
    // and takes the default assignment below, once the clips are read.
    if (const auto* character = encoded.member("character")) {
      if (character->kind != Json::Kind::null) {
        Uuid assigned;
        if (!read_string(encoded, "character", assigned, error) || assigned.text().empty())
          return invalid(error.empty() ? "animation clip source character is invalid" : error);
        source.character = std::move(assigned);
      }
    } else {
      sources_without_character.push_back(source.id);
    }
    if (encoded.member("loop") && !read_bool(encoded, "loop", source.loop, error)) return invalid(error);
    // GAME-031: the Action's events; absent when the source carries none.
    if (const auto* events = encoded.member("events")) {
      if (!expect_kind(events, Json::Kind::array, "source events", error) ||
          events->array.size() > kAnimationSourceEvents)
        return invalid(error.empty() ? "animation clip source events are invalid" : error);
      for (const auto& entry : events->array) {
        AnimationEvent event;
        double integer{};
        if (entry.kind != Json::Kind::object || !read_string(entry, "id", event.id, error) ||
            !read_string(entry, "name", event.name, error) || !read_number(entry, "frame", event.frame, error) ||
            !read_number(entry, "integer", integer, error) || !read_number(entry, "number", event.number, error) ||
            !read_string(entry, "text", event.text, error) || !is_uuid_v7(event.id.text()) ||
            !identities.insert(event.id.text()).second || !valid_animation_event(event) ||
            std::floor(integer) != integer || integer < -2147483648.0 || integer > 2147483647.0)
          return invalid(error.empty() ? "animation clip source event is invalid" : error);
        event.integer = static_cast<std::int32_t>(integer);
        source.events.push_back(std::move(event));
      }
    }
    decoded.mutable_animation_clip_library().sources.push_back(std::move(source));
  }
  for (const auto& encoded : placed->array) {
    AnimationClip clip;
    std::string before, after;
    const auto* bindings = encoded.member("bindings");
    const auto* repeat = encoded.member("repeat");
    if (encoded.kind != Json::Kind::object || !read_string(encoded, "id", clip.id, error) ||
        !read_string(encoded, "source", clip.source, error) || !read_string(encoded, "root", clip.root, error) ||
        !read_number(encoded, "cycle_start", clip.cycle_start, error) ||
        !read_number(encoded, "cycle_end", clip.cycle_end, error) ||
        !read_number(encoded, "origin", clip.origin, error) ||
        !read_number(encoded, "cycle_length", clip.cycle_length, error) ||
        !read_number(encoded, "start", clip.start, error) || !read_number(encoded, "end", clip.end, error) ||
        !read_string(encoded, "before", before, error) || !read_string(encoded, "after", after, error) ||
        !read_number(encoded, "blend_in", clip.blend_in, error) ||
        !read_number(encoded, "blend_out", clip.blend_out, error) ||
        !parse_animation_clip_policy(before) || !parse_animation_clip_policy(after) ||
        !expect_kind(repeat, Json::Kind::boolean, "clip repeat", error) ||
        !expect_kind(bindings, Json::Kind::array, "clip bindings", error) ||
        !is_uuid_v7(clip.id.text()) || !identities.insert(clip.id.text()).second)
      return invalid(error.empty() ? "animation clip is invalid" : error);
    if (encoded.member("layer")) {
      Uuid layer;
      if (!read_string(encoded, "layer", layer, error)) return invalid(error);
      clip.layer = std::move(layer);
    }
    clip.repeat = repeat->boolean;
    clip.before = *parse_animation_clip_policy(before);
    clip.after = *parse_animation_clip_policy(after);
    const auto read_bindings = [&](const Json& list, std::vector<AnimationClipBinding>& into) {
      for (const auto& encoded_binding : list.array) {
        AnimationClipBinding binding;
        if (encoded_binding.kind != Json::Kind::object || !read_string(encoded_binding, "slot", binding.slot, error) ||
            !read_string(encoded_binding, "target", binding.target, error))
          return false;
        into.push_back(std::move(binding));
      }
      return true;
    };
    if (!read_bindings(*bindings, clip.bindings)) return invalid(error.empty() ? "animation clip binding is invalid" : error);
    if (const auto* embedded = encoded.member("embedded")) {
      if (!expect_kind(embedded, Json::Kind::array, "clip embedded IDs", error) || !read_bindings(*embedded, clip.embedded))
        return invalid(error.empty() ? "animation clip embedded ID is invalid" : error);
    }
    if (encoded.member("retarget_map")) {
      Uuid map;
      if (!read_string(encoded, "retarget_map", map, error)) return invalid(error);
      clip.retarget_map = std::move(map);
    }
    if (encoded.member("root_motion")) {
      std::string motion;
      if (!read_string(encoded, "root_motion", motion, error) || !parse_root_motion(motion))
        return invalid(error.empty() ? "clip root_motion is invalid" : error);
      clip.root_motion = *parse_root_motion(motion);
    }
    decoded.mutable_animation_clip_library().clips.push_back(std::move(clip));
  }
  // The default assignment (GAME-003): a source saved before Actions is its first clip's root's Action.
  if (!sources_without_character.empty()) {
    auto& library = decoded.mutable_animation_clip_library();
    for (const auto& id : sources_without_character)
      std::ranges::find(library.sources, id, &AnimationSource::id)->character =
          animation_source_default_character(library, id);
  }
  if (const auto* maps = clips->member("maps")) {
    if (!expect_kind(maps, Json::Kind::array, "retarget maps", error) || maps->array.size() > kMaximumRetargetMaps)
      return invalid(error.empty() ? "too many retarget maps" : error);
    for (const auto& encoded : maps->array) {
      RetargetMap map;
      std::string motion, facing;
      const auto* pairs = encoded.member("pairs");
      const auto* skipped = encoded.member("skipped");
      const auto* skip_later = encoded.member("skip_later");
      if (encoded.kind != Json::Kind::object || !read_string(encoded, "id", map.id, error) ||
          !read_string(encoded, "source", map.source, error) || !read_string(encoded, "target", map.target, error) ||
          !read_string(encoded, "root_motion", motion, error) || !read_string(encoded, "facing", facing, error) ||
          !parse_root_motion(motion) || !parse_retarget_facing(facing) ||
          !expect_kind(pairs, Json::Kind::array, "retarget map pairs", error) ||
          !expect_kind(skipped, Json::Kind::array, "retarget map skips", error) ||
          !expect_kind(skip_later, Json::Kind::boolean, "retarget map skip_later", error) ||
          !is_uuid_v7(map.id.text()) || !identities.insert(map.id.text()).second ||
          pairs->array.size() > kMaximumCharacterChains ||
          skipped->array.size() > kMaximumCharacterChains * kMaximumCharacterChainParts)
        return invalid(error.empty() ? "retarget map is invalid" : error);
      map.root_motion = *parse_root_motion(motion);
      map.facing = *parse_retarget_facing(facing);
      map.skip_later = skip_later->boolean;
      if (encoded.member("size_ratio")) {
        double ratio = 0.0;
        if (!read_number(encoded, "size_ratio", ratio, error) || !std::isfinite(ratio) || ratio <= 0.0)
          return invalid(error.empty() ? "retarget map size_ratio is invalid" : error);
        map.size_ratio = ratio;
      }
      for (const auto& encoded_pair : pairs->array) {
        RetargetChainPair pair;
        std::string transfer, translation;
        if (encoded_pair.kind != Json::Kind::object ||
            !read_string(encoded_pair, "source_chain", pair.source_chain, error) ||
            !read_string(encoded_pair, "target_chain", pair.target_chain, error) ||
            !read_string(encoded_pair, "transfer", transfer, error) || !parse_retarget_transfer(transfer))
          return invalid(error.empty() ? "retarget map pair is invalid" : error);
        pair.transfer = *parse_retarget_transfer(transfer);
        // Absent: Scaled, the default.
        if (encoded_pair.member("translation")) {
          if (!read_string(encoded_pair, "translation", translation, error) || !parse_retarget_translation(translation))
            return invalid(error.empty() ? "retarget map pair translation is invalid" : error);
          pair.translation = *parse_retarget_translation(translation);
        }
        if (encoded_pair.member("ratio")) {
          double ratio = 0.0;
          if (!read_number(encoded_pair, "ratio", ratio, error) || !std::isfinite(ratio) || ratio <= 0.0)
            return invalid(error.empty() ? "retarget map pair ratio is invalid" : error);
          pair.ratio = ratio;
        }
        map.pairs.push_back(std::move(pair));
      }
      for (const auto& entry : skipped->array) {
        if (entry.kind != Json::Kind::string || !is_uuid_v7(entry.string))
          return invalid("retarget map skip is invalid");
        map.skipped.emplace_back(entry.string);
      }
      decoded.mutable_animation_clip_library().maps.push_back(std::move(map));
    }
  }
}
const auto* tracks = root.member("animation_tracks");
if (!expect_kind(tracks, Json::Kind::array, "animation_tracks", error))
  return invalid(error);
std::set<std::pair<std::string, std::string>> addresses;
for (const auto& encoded_track : tracks->array) {
  AnimationTrack track;
  const auto result=read_animation_track(encoded_track,track,identities,addresses);
  if (!result.ok) return result;
  decoded.mutable_animation_tracks().push_back(std::move(track));
}
