// Object-independent hold spans. Unkeyed clocks/history retain exact-time keys;
// ordinary spatial objects share spans according to their authored tracks.
namespace {
struct PlaybackHoldSpans final {
  // Empty: no frames share a span.
  std::shared_ptr<const PlaybackTimeMap> map;
  // False: the cache had no room for the map, so the answer is not the document's.
  bool budgeted{true};
};

// A clip held by a frozen Temporal Shift (animation_time_dependencies.hpp) still
// appears at its timeline start and disappears at its end: its active scene frames.
std::vector<PlaybackFrameSpan> frozen_video_clips(const Document& document) {
  std::vector<PlaybackFrameSpan> result;
  for (const auto& image : document.raster.images()) {
    if (!image.video || is_editorial_audio(image)) continue;
    const auto* board = document.owning_artboard(image.id);
    const double fps = board ? document.timeline(board->id).fps : document.timeline().fps;
    if (!(fps > 0)) continue;
    const auto active = [&](double frame) { return video_source_time(document, image, frame / fps).has_value(); };
    // Seconds [start, end) to whole frames, then settled against the clip's own mapping.
    double first = std::ceil(image.video->start_seconds * fps - 1.e-6);
    double last = std::ceil(video_clip_end(document, image) * fps - 1.e-6) - 1;
    for (int i = 0; i < 4 && first <= last && !active(first); ++i) ++first;
    for (int i = 0; i < 4 && active(first - 1); ++i) --first;
    for (int i = 0; i < 4 && last >= first && !active(last); ++i) --last;
    for (int i = 0; i < 4 && active(last + 1); ++i) ++last;
    result.push_back({first, last});
  }
  return result;
}

// Reads the animation tracks, the group records (Drawing Layer sheets) and the
// frozen clips' active frames.
PlaybackHoldSpans playback_hold_spans(const Document& document, const std::vector<PlaybackFrameSpan>& clips) {
  // Hold identities must not move when the transport range grows or shrinks.
  // These are the document's supported sample bounds, not playback bounds.
  constexpr double first_frame = -1e9, last_frame = 1e9;
  std::uint64_t count = 1;
  for (const auto& track : document.composed_read_animation_tracks()) if (track.enabled) count += track.keys.size() + 2;
  for (const auto& group : document.groups())
    if (group.drawing_sheet) count += group.drawing_sheet->exposures.size() * 2 + 2 + drawing_tween_frames(*group.drawing_sheet).size();
  count += clips.size() * 3;
  auto accounting = PlaybackCache::instance().reserve(sizeof(PlaybackTimeMap) + count * sizeof(PlaybackFrameSpan) * 4);
  if (!accounting) return {{}, false};
  auto result = std::make_shared<PlaybackTimeMap>(); result->accounting = std::move(accounting);
  result->holds.push_back({first_frame, last_frame});
  const auto intersect = [&](const std::vector<PlaybackFrameSpan>& holds) {
    std::vector<PlaybackFrameSpan> intersection;
    std::size_t i{}, j{};
    while (i < result->holds.size() && j < holds.size()) {
      const auto a = result->holds[i], b = holds[j];
      const auto first = std::max(a.first, b.first), last = std::min(a.last, b.last);
      if (first < last) intersection.push_back({first, last});
      if (a.last <= b.last) ++i; else ++j;
    }
    result->holds = std::move(intersection);
    return !result->holds.empty();
  };
  for (const auto& track : document.composed_read_animation_tracks()) {
    if (!track.enabled || track.keys.empty()) continue;
    // Extrapolated cycles and procedural arrivals/departures may move outside
    // ordinary key intervals. Never infer a hold merely from equal endpoint values.
    if (track.settings.before != AnimationExtrapolation::hold || track.settings.after != AnimationExtrapolation::hold ||
        std::ranges::any_of(track.keys, [](const auto& key) { return key.procedure || key.departure_procedure; })) return {};
    if (track.keys.size() == 1) continue;
    std::vector<PlaybackFrameSpan> holds;
    const auto append = [&](double first, double last) {
      first = std::max(first, first_frame); last = std::min(last, last_frame);
      if (first <= last) holds.push_back({first, last});
    };
    append(first_frame, std::ceil(track.keys.front().frame) - 1);
    for (std::size_t i = 0; i + 1 < track.keys.size(); ++i) {
      const auto& a = track.keys[i]; const auto& b = track.keys[i + 1];
      bool held = !continuous_animation_type(track.value_type) || a.interpolation == AnimationInterpolation::step;
      if (!held && track.value_type == AnimationValueType::number && a.value == b.value) {
        held = a.interpolation == AnimationInterpolation::linear ||
            (animation_key_control(track, i, false).y == 0 && animation_key_control(track, i + 1, true).y == 0);
      }
      if (held) append(std::ceil(a.frame), std::ceil(b.frame) - 1);
    }
    append(std::ceil(track.keys.back().frame), last_frame);
    if (!intersect(holds)) return {};
  }
  // Drawing Layers hold between exposed-drawing changes, so held cels on twos
  // reuse one cached frame while property animation can still split spans. Tween
  // spans change on every in-between (every Step).
  for (const auto& group : document.groups()) {
    if (!group.drawing_sheet) continue;
    std::vector<PlaybackFrameSpan> holds;
    double first = first_frame;
    auto changes = drawing_change_frames(*group.drawing_sheet);
    const auto tweens = drawing_tween_frames(*group.drawing_sheet);
    changes.insert(changes.end(), tweens.begin(), tweens.end());
    std::ranges::sort(changes);
    for (const auto change : changes) {
      if (change <= first || change > last_frame) continue;
      holds.push_back({first, double(change) - 1});
      first = change;
    }
    holds.push_back({first, last_frame});
    if (!intersect(holds)) return {};
  }
  // Before, during and after each frozen clip.
  for (const auto& clip : clips) {
    std::vector<PlaybackFrameSpan> holds;
    if (clip.first > first_frame) holds.push_back({first_frame, clip.first - 1});
    if (clip.first <= clip.last) holds.push_back(clip);
    if (clip.last < last_frame) holds.push_back({std::max(clip.first, clip.last + 1), last_frame});
    if (!intersect(holds)) return {};
  }
  return {std::move(result)};
}
}

std::shared_ptr<const PlaybackTimeMap> RectangleEvaluator::playback_time_map(const Document& document) {
  if (playback_has_time_dependencies(document)) return {};
  // A clip's coverage, policies and other clips decide which keys apply where, so frames are not shared.
  if (!document.animation_clips().empty()) return {};
  // Layer tracks live outside the held Base storage, so a layered document rebuilds its spans.
  const bool layered = &document.composed_read_animation_tracks() != &document.base_animation_tracks();
  // The spans last built stay right while the document still shares the track and group
  // storage they were built from: both are held here, and held storage is never written.
  auto clips = frozen_video_clips(document);
  const bool same_sources = !layered && playback_hold_tracks_ == document.animation_tracks_ &&
      &playback_hold_groups_.values() == &document.groups_.values() && playback_hold_clips_ == clips;
  if (!same_sources) {
    auto spans = playback_hold_spans(document, clips);
    playback_hold_clips_ = std::move(clips);
    playback_hold_map_ = std::move(spans.map);
    if (spans.budgeted && !layered) {
      playback_hold_tracks_ = document.animation_tracks_;
      playback_hold_groups_ = document.groups_;
    } else {
      // Ask again on the next edit: room may have come back.
      playback_hold_tracks_.reset();
      playback_hold_groups_ = {};
    }
  }
  return playback_hold_map_;
}
