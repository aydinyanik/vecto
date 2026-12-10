const std::optional<KeyframeCommitFeedback>&
TimelineCommands::keyframe_commit_feedback() const noexcept {
  return editor_.timeline_.keyframe_commit_feedback;
}

bool TimelineCommands::can_undo_revision(std::uint64_t revision) const noexcept {
  return revision == editor_.session_.history_revision && editor_.session_.document_open && !editor_.session_.undo.empty() &&
      !editor_.session_.transaction && !editor_.session_.text_edit && !editor_.session_.text_edit_start && !editor_.tools_.pencil_stroke &&
      !editor_.tools_.pen_session && !editor_.timeline_.motion_audition && !editor_.tools_.effect_compare;
}

ActionResult TimelineCommands::undo_revision(std::uint64_t revision) {
  if (!can_undo_revision(revision))
    return {false, "The edit is no longer the latest committed undoable action"};
  return editor_.session.undo();
}

void EditorCore::record_keyframe_insertions(const HistoryEntry& entry,
                                        const std::vector<Uuid>& moved_owners) {
  const auto& before = entry.before.document->container_animation_tracks();
  const auto& after = entry.after.document->container_animation_tracks();
  if (&before == &after) return;

  std::unordered_set<std::string_view> old_keys;
  std::unordered_map<std::string_view, const AnimationTrack*> old_tracks;
  for (const auto& track : before) {
    old_tracks.emplace(track.id.text(), &track);
    for (const auto& key : track.keys) old_keys.insert(key.id.text());
  }
  std::unordered_set<std::string_view> moved;
  for (const auto& owner : moved_owners) moved.insert(owner.text());
  std::unordered_set<std::string_view> qualifying;
  bool inserted{};
  for (const auto& track : after) {
    bool track_inserted{};
    for (const auto& key : track.keys)
      if (!old_keys.contains(key.id.text())) { track_inserted = true; break; }
    if (!track_inserted) continue;
    inserted = true;
    if (!moved.contains(track.owner.text()) ||
        (track.property != kTransformPositionX && track.property != kTransformPositionY)) continue;
    const auto old = old_tracks.find(track.id.text());
    if (old == old_tracks.end() || old->second->keys.empty() ||
        old->second->owner != track.owner || old->second->property != track.property) continue;
    if (entry.before.document->contains_node(track.owner))
      qualifying.insert(track.owner.text());
  }
  if (!inserted) return;
  KeyframeCommitFeedback feedback;
  feedback.revision = session_.history_revision;
  feedback.inserted_at = std::chrono::steady_clock::now();
  if (timeline_.keyframe_commit_feedback)
    feedback.previous_inserted_at = timeline_.keyframe_commit_feedback->inserted_at;
  for (const auto& owner : moved_owners) {
    if (!qualifying.erase(owner.text())) continue;
    const auto position = [&](const Document& document) {
      Point result = document.transform_of(owner)->position;
      for (const auto property : {kTransformPositionX, kTransformPositionY}) {
        const auto* track = document.find_container_animation_track(owner, property);
        const auto sample = track ? sample_track(*track, timeline_.current_frame) : std::nullopt;
        if (sample) if (const auto* number = std::get_if<double>(&*sample)) {
          if (property == kTransformPositionX) result.x = *number;
          else result.y = *number;
        }
      }
      return result;
    };
    // Compare displayed local positions, not authored bases or pointer travel.
    // Disabled/empty tracks retain the base coordinate on both sides.
    const auto from = position(*entry.before.document);
    const auto to = position(*entry.after.document);
    const auto changed = [](double a, double b) {
      return std::abs(a - b) > 1e-9 * std::max({1.0, std::abs(a), std::abs(b)});
    };
    if (changed(from.x, to.x) || changed(from.y, to.y)) feedback.moved_owners.push_back(owner);
  }
  timeline_.keyframe_commit_feedback = std::move(feedback);
}
