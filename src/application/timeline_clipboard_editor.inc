ActionResult TimelineCommands::copy_timeline_animation(bool selected_keys) {
  if (editor_.session_.transaction) return failure("finish the active transaction first");
  std::vector<AnimationTrack> copied;
  for (const auto& id : editor_.timeline_.timeline_selection.tracks) {
    const auto* track = editor_.session_.document.find_container_animation_track(id);
    if (!track) return failure("track does not exist");
    auto copy = *track;
    if (selected_keys) std::erase_if(copy.keys, [&](const auto& key) {
      return !contains(editor_.timeline_.timeline_selection.keys, TrackKeyRef{id, key.id});
    });
    if (!selected_keys || !copy.keys.empty()) copied.push_back(std::move(copy));
  }
  if (copied.empty()) return failure(selected_keys ? "select keys to copy" : "select tracks to copy");
  editor_.timeline_.timeline_clipboard = std::move(copied);
  editor_.timeline_.timeline_clipboard_keys = selected_keys;
  return success();
}

ActionResult TimelineCommands::paste_timeline_animation() {
  if (editor_.session_.transaction) return failure("finish the active transaction first");
  if (editor_.timeline_.timeline_clipboard.empty()) return failure("copy timeline tracks or keys first");
  struct Paste { std::size_t source; AnimationPropertyAddress target; };
  std::vector<Paste> destinations;
  if (editor_.timeline_.timeline_selection.tracks.empty()) {
    for (const auto& owner : editor_.session_.selection.ordered)
      for (std::size_t i = 0; i < editor_.timeline_.timeline_clipboard.size(); ++i)
        destinations.push_back({i, {owner, editor_.timeline_.timeline_clipboard[i].property}});
  } else {
    for (std::size_t i = 0; i < editor_.timeline_.timeline_selection.tracks.size(); ++i) {
      const auto* target = editor_.session_.document.find_container_animation_track(editor_.timeline_.timeline_selection.tracks[i]);
      if (!target) return failure("destination track does not exist");
      std::size_t source{};
      if (editor_.timeline_.timeline_clipboard.size() > 1) {
        // Match channels when possible; equally-sized arbitrary selections map
        // in selection order. A single source broadcasts to every destination.
        const auto match = std::ranges::find(editor_.timeline_.timeline_clipboard, target->property, &AnimationTrack::property);
        if (match != editor_.timeline_.timeline_clipboard.end() && std::ranges::count(editor_.timeline_.timeline_clipboard, target->property,
              &AnimationTrack::property) == 1) source = std::size_t(match - editor_.timeline_.timeline_clipboard.begin());
        else if (editor_.timeline_.timeline_clipboard.size() == editor_.timeline_.timeline_selection.tracks.size()) source = i;
        else return failure("select matching channels or one destination per copied track");
      }
      destinations.push_back({source, {target->owner, target->property}});
    }
  }
  if (destinations.empty()) return failure("select destination tracks or objects");
  for (std::size_t i = 0; i < destinations.size(); ++i)
    for (std::size_t j = 0; j < i; ++j)
      if (destinations[i].target == destinations[j].target)
        return failure("select separate destination tracks for the copied channels");
  std::optional<double> offset;
  if (editor_.timeline_.timeline_clipboard_keys) {
    double first = std::numeric_limits<double>::max();
    for (const auto& track : editor_.timeline_.timeline_clipboard)
      for (const auto& key : track.keys) first = std::min(first, key.frame);
    offset = double(editor_.timeline_.current_frame) - first;
  }
  const auto before = editor_.snapshot();
  Document candidate = editor_.session_.document;
  std::vector<Uuid> owners, tracks;
  std::vector<TrackKeyRef> keys;
  for (const auto& paste : destinations) {
    if (tracking_channel_locked(candidate, paste.target, true)) return failure(kTrackingLockedKeysText);
    // Channels of one 3D color are checked together once all are staged (CORE-035).
    if (!candidate.paste_animation_track(editor_.timeline_.timeline_clipboard[paste.source], paste.target, offset, &keys,
            false))
      return failure("the copied animation is incompatible with a destination; nothing was pasted");
    if (!contains(owners, paste.target.owner)) owners.push_back(paste.target.owner);
    tracks.push_back(candidate.find_container_animation_track(paste.target.owner, paste.target.property)->id);
  }
  for (const auto& paste : destinations)
    if (!rendering_colors_fit(candidate, paste.target.owner, paste.target.property))
      return failure("the copied animation is incompatible with a destination; nothing was pasted");
  const auto normalization = plan_layer_3d_normalization(editor_.session_.document, candidate, owners);
  if (const auto result = Layer3DAuthoring(editor_.hierarchy).apply(candidate, normalization); !result.ok) return result;
  publish_component_edit(editor_.session_.document, std::move(candidate), owners);
  editor_.timeline_.timeline_selection = {std::move(tracks), editor_.timeline_.timeline_clipboard_keys ? keys : std::vector<TrackKeyRef>{},
      editor_.timeline_.timeline_clipboard_keys && !keys.empty() ? std::optional{keys.back()} : std::nullopt,
      !editor_.timeline_.timeline_clipboard_keys, {}, {}};
  editor_.evaluate();
  editor_.push_history(editor_.timeline_.timeline_clipboard_keys ? "Paste Keys" : "Paste Tracks", before);
  return success();
}
