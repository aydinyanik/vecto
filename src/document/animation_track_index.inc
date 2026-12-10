// Included by animation_document.cpp: find_base_animation_track() index (P19).
struct Document::AnimationTrackIndex {
  explicit AnimationTrackIndex(const std::shared_ptr<std::vector<AnimationTrack>>& tracks)
      : source(tracks) {
    by_id.reserve(tracks->size());
    bindings.reserve(tracks->size());
    for (std::size_t index = 0; index < tracks->size(); ++index) {
      const auto& track = (*tracks)[index];
      by_id.try_emplace(track.id.text(), index);  // First match wins, as in a scan.
      by_owner[track.owner.text()].push_back(index);
      bindings.push_back(bind_authored_property(track.property));
    }
  }
  [[nodiscard]] bool describes(
      const std::shared_ptr<std::vector<AnimationTrack>>& tracks) const noexcept {
    return !source.owner_before(tracks) && !tracks.owner_before(source);
  }
  std::weak_ptr<std::vector<AnimationTrack>> source;
  std::unordered_map<std::string, std::size_t> by_id;
  // Track positions per owner in storage order.
  std::unordered_map<std::string, std::vector<std::size_t>> by_owner;
  // Compiled animation bindings in storage order (B7).
  std::vector<PropertyBinding> bindings;
};

Document::AnimationTrackLookup::AnimationTrackLookup(const AnimationTrackLookup& other) noexcept {
  // A clean index describes shared immutable tracks, so copies reuse it.
  if (other.dirty_) return;
  const std::lock_guard lock(other.mutex_);
  index_ = other.index_;
  ready_.store(index_.get(), std::memory_order_release);
}

Document::AnimationTrackLookup& Document::AnimationTrackLookup::operator=(
    const AnimationTrackLookup& other) noexcept {
  if (this == &other) return *this;
  std::shared_ptr<const AnimationTrackIndex> shared;
  if (!other.dirty_) {
    const std::lock_guard lock(other.mutex_);
    shared = other.index_;
  }
  index_ = std::move(shared);
  ready_.store(index_.get(), std::memory_order_release);
  dirty_ = false;
  return *this;
}

void Document::AnimationTrackLookup::reset(bool dirty) noexcept {
  ready_.store(nullptr, std::memory_order_release);
  index_.reset();
  dirty_ = dirty;
}

const Document::AnimationTrackIndex* Document::AnimationTrackLookup::built(
    const std::shared_ptr<std::vector<AnimationTrack>>& tracks) const noexcept {
  if (dirty_) return nullptr;
  const auto* ready = ready_.load(std::memory_order_acquire);
  return ready && ready->describes(tracks) ? ready : nullptr;
}

const Document::AnimationTrackIndex* Document::AnimationTrackLookup::get(
    const std::shared_ptr<std::vector<AnimationTrack>>& tracks) const noexcept {
  if (dirty_) return nullptr;
  // A published index is never replaced during const access; a stale one
  // (missed reset) only disables the index.
  if (const auto* ready = ready_.load(std::memory_order_acquire))
    return ready->describes(tracks) ? ready : nullptr;
  try {
    const std::lock_guard lock(mutex_);
    if (const auto* ready = ready_.load(std::memory_order_relaxed))
      return ready->describes(tracks) ? ready : nullptr;
    index_ = std::make_shared<const AnimationTrackIndex>(tracks);
    ready_.store(index_.get(), std::memory_order_release);
    return index_.get();
  } catch (...) {
    return nullptr;
  }
}

std::span<const PropertyBinding> Document::animation_track_bindings() const noexcept {
  if (const auto* index = animation_track_lookup_.get(animation_tracks_)) return index->bindings;
  return {};
}

std::optional<std::span<const std::size_t>> Document::animation_track_positions(
    const Uuid& owner) const noexcept {
  const auto* index = animation_track_lookup_.built(animation_tracks_);
  if (!index) return std::nullopt;
  const auto found = index->by_owner.find(owner.text());
  if (found == index->by_owner.end()) return std::span<const std::size_t>{};
  return std::span<const std::size_t>{found->second};
}

const AnimationTrack* Document::find_base_animation_track(const Uuid& id) const noexcept {
  const auto& tracks = base_animation_tracks();
  if (const auto* index = animation_track_lookup_.get(animation_tracks_)) {
    const auto found = index->by_id.find(id.text());
    return found == index->by_id.end() ? nullptr : &tracks[found->second];
  }
  const auto found = std::ranges::find(tracks, id, &AnimationTrack::id);
  return found == tracks.end() ? nullptr : &*found;
}

const AnimationTrack* Document::find_base_animation_track(
    const Uuid& owner, std::string_view property) const noexcept {
  const auto component = parse_color_component_property(property);
  const auto color_property = component ? component->color_property : property;
  const auto* alias = color_property == kBaseFillColor || color_property == kBaseStrokeColor
      ? animation_color_entry(*this,owner,color_property) : nullptr;
  const auto matches = [&](const AnimationTrack& track) {
    return track.owner == owner && (track.property == property ||
        animation_color_alias_matches(alias,track.property,component));
  };
  const auto& tracks = base_animation_tracks();
  if (const auto* index = animation_track_lookup_.get(animation_tracks_)) {
    const auto found = index->by_owner.find(owner.text());
    if (found == index->by_owner.end()) return nullptr;
    for (const auto position : found->second)
      if (matches(tracks[position])) return &tracks[position];
    return nullptr;
  }
  const auto found = std::ranges::find_if(tracks, matches);
  return found == tracks.end() ? nullptr : &*found;
}
