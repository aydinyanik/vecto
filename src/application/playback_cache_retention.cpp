#include "playback_cache_internal.hpp"
#include <algorithm>
#include <bit>
#include <string>
#include <unordered_set>
#include <utility>

namespace vecto::core {
namespace {
std::uint64_t held_frame(const PlaybackFrameKey& frame) { return std::bit_cast<std::uint64_t>(frame.span().first); }

// Only the shown view keeps its entries. One view of a heavy document can hold several GiB
// (a cached range of effect images), so keeping the view before it too would double that.
constexpr std::size_t kRecentViews = 1;
// Left views remembered for entries a cancelled range retains late.
constexpr std::size_t kLeftViews = 16;
}  // namespace

void PlaybackCache::Impl::note_view(std::uint64_t session, const std::string& view, double view_scale) {
  // No view (a resize, an overlay preview on the canvas) shows nothing new: what the last
  // view retained stays for the canvas returning to it.
  if (view.empty()) return;
  auto& history = views[session];
  const std::pair<std::string, double> shown{view, view_scale};
  if (!history.recent.empty() && history.recent.front() == shown) return;
  std::erase(history.recent, shown);
  history.recent.insert(history.recent.begin(), shown);
  const auto shows = [&](const std::string& candidate) {
    return std::ranges::any_of(history.recent, [&](const auto& kept) { return kept.first == candidate; });
  };
  while (history.recent.size() > kRecentViews) {
    auto gone = std::move(history.recent.back().first);
    history.recent.pop_back();
    // A view still shown at another scale is not left.
    if (shows(gone) || std::ranges::find(history.left, gone) != history.left.end()) continue;
    if (history.left.size() == kLeftViews) history.left.erase(history.left.begin());
    history.left.push_back(std::move(gone));
  }
  std::erase_if(history.left, shows);
  left_views_pending = true;
}

void PlaybackCache::Impl::release_left_views() {
  if (!left_views_pending) return;
  left_views_pending = false;
  std::erase_if(views, [&](const auto& item) {
    const auto session = sessions.find(item.first);
    return session == sessions.end() || session->second.expired();
  });
  bool released{};
  for (auto entry = entries.begin(); entry != entries.end();) {
    const auto& key = entry->first;
    const auto& frame = entry->second.value->frame;
    const auto history = views.find(frame.session_id);
    bool left{};
    // Entries of stale sessions and publications are released by their own invalidation.
    if (history != views.end() && !history->second.recent.empty() && PlaybackCache::instance().valid(frame)) {
      // Keyed by its evaluation scale (Output Resolution entries are not), which neither a shown
      // view nor the session's range has (a range for display-only output frames evaluates at
      // the output scale, whatever the zoom).
      const auto session = frame.session.lock();
      const bool range_scale = session && session->range.session_id != 0 && session->range.view_scale == frame.view_scale;
      const bool scale_shown = range_scale ||
          std::ranges::any_of(history->second.recent, [&](const auto& kept) { return kept.second == frame.view_scale; });
      const bool scale_left = !scale_shown && key.starts_with(playback_frame_key_prefix(frame));
      const bool view_left = std::ranges::any_of(history->second.left, [&](const std::string& view) {
        return key.find(view) != std::string::npos;
      });
      left = scale_left || view_left;
    }
    if (left) {
      entry = entries.erase(entry);
      ++metrics.evictions;
      released = true;
    } else {
      ++entry;
    }
  }
  if (released) ++metrics.revision;
}

bool PlaybackCache::valid(const PlaybackFrameKey& frame) const {
  std::lock_guard lock(impl_->mutex);
  const auto session = frame.session.lock();
  if (impl_->preferences.mode == PlaybackCacheMode::off || !session || frame.source != session->source ||
      frame.storage != session->storage || (frame.range_ticket && frame.range_ticket != session->range_generation)) return false;
  if (frame.publication == session->publication) return true;
  // A frame a track edit left unchanged keeps what the publications since its carry retained.
  if (session->carried.empty() || frame.publication > session->publication) return false;
  const auto carried = session->carried.find(held_frame(frame));
  return carried != session->carried.end() && frame.publication >= carried->second;
}

std::vector<PlaybackFrameSpan> PlaybackCache::retained_spans(const std::shared_ptr<PlaybackSession>& session,
                                                             std::string_view evaluation) const {
  std::lock_guard lock(impl_->mutex);
  std::vector<PlaybackFrameSpan> spans;
  const auto add = [&](const PlaybackFrameKey& frame) {
    if (frame.session_id == session->id && frame.evaluation == evaluation && valid(frame)) spans.push_back(frame.span());
  };
  for (const auto& [key, entry] : impl_->entries) add(entry.value->frame);
  for (const auto& [key, ready] : impl_->ready) add(ready.frame);
  std::ranges::sort(spans, [](const PlaybackFrameSpan& a, const PlaybackFrameSpan& b) {
    return a.first != b.first ? a.first < b.first : a.last < b.last;
  });
  const auto [first, last] = std::ranges::unique(spans, [](const auto& a, const auto& b) {
    return a.first == b.first && a.last == b.last;
  });
  spans.erase(first, last);
  return spans;
}

void PlaybackCache::retain_frames(const std::shared_ptr<PlaybackSession>& session,
                                  const std::function<bool(const PlaybackFrameKey&)>& keep) {
  std::lock_guard lock(impl_->mutex);
  std::unordered_map<std::uint64_t, std::uint64_t> carried;
  const auto kept = [&](const PlaybackFrameKey& frame) {
    if (frame.session_id != session->id || !valid(frame) || !keep(frame)) return false;
    const auto held = held_frame(frame);
    const auto earlier = session->carried.find(held);
    carried.try_emplace(held, earlier != session->carried.end() ? earlier->second : session->publication.load());
    return true;
  };
  // Kept records leave the maps while invalidate() retires the rest of the session.
  std::vector<std::pair<std::string, Impl::Entry>> entries;
  for (auto it = impl_->entries.begin(); it != impl_->entries.end();) {
    if (!kept(it->second.value->frame)) { ++it; continue; }
    entries.emplace_back(it->first, std::move(it->second));
    it = impl_->entries.erase(it);
  }
  std::vector<std::pair<std::string, Impl::Ready>> ready;
  for (auto it = impl_->ready.begin(); it != impl_->ready.end();) {
    if (!kept(it->second.frame)) { ++it; continue; }
    ready.emplace_back(it->first, std::move(it->second));
    it = impl_->ready.erase(it);
  }
  invalidate(session);
  session->carried = std::move(carried);
  // The source did not change, so kept records keep their keys and values.
  std::unordered_set<std::string> keys;
  for (auto& [key, entry] : entries) { keys.insert(key); impl_->entries.emplace(std::move(key), std::move(entry)); }
  for (auto& [key, item] : ready) {
    keys.insert(item.required.begin(), item.required.end());
    impl_->ready.emplace(std::move(key), std::move(item));
  }
  // A dropped frame's disk record would otherwise answer its unchanged key with old pixels.
  const auto prefix = std::to_string(session->id) + ":" + std::to_string(session->source.load()) + ":" +
      std::to_string(session->storage.load()) + ":";
  std::erase_if(impl_->disk, [&](const auto& record) {
    if (!record.first.starts_with(prefix) || keys.contains(record.first)) return false;
    const auto cost = record.first.capacity() + record.second.file.native().size() * sizeof(std::filesystem::path::value_type) + 256;
    impl_->disk_metadata -= std::min(impl_->disk_metadata, cost);
    return true;
  });
  ++impl_->metrics.revision;
}

void PlaybackCache::invalidate_except_checked(const std::shared_ptr<PlaybackSession>& session) {
  std::lock_guard lock(impl_->mutex);
  const auto checked = ":" + std::string(kPlaybackCheckedAddress);
  std::vector<std::pair<std::string, Impl::Entry>> entries;
  for (auto it = impl_->entries.begin(); it != impl_->entries.end();) {
    const auto& value = *it->second.value;
    if (value.frame.session_id != session->id || !valid(value.frame) || it->first.find(checked) == std::string::npos ||
        (value.kind != PlaybackCacheKind::effect && value.kind != PlaybackCacheKind::pixels)) { ++it; continue; }
    entries.emplace_back(it->first, std::move(it->second));
    it = impl_->entries.erase(it);
  }
  invalidate(session);
  // The source did not change, so kept images keep their keys; they join the new publication.
  // The payload stays owned through the original value: its renderer releases GPU images on its
  // own thread once only it holds that value (SkiaPlaybackCache::drain), never an evicting worker.
  for (auto& [key, entry] : entries) {
    auto value = std::make_shared<PlaybackCacheValue>(*entry.value);
    value->payload = std::shared_ptr<const void>(entry.value, entry.value->payload.get());
    value->frame.publication = session->publication;
    entry.value = std::move(value);
    impl_->entries.emplace(std::move(key), std::move(entry));
  }
  const auto prefix = std::to_string(session->id) + ":" + std::to_string(session->source.load()) + ":" +
      std::to_string(session->storage.load()) + ":";
  std::erase_if(impl_->disk, [&](const auto& record) {
    if (!record.first.starts_with(prefix) || record.first.find(checked) != std::string::npos) return false;
    const auto cost = record.first.capacity() + record.second.file.native().size() * sizeof(std::filesystem::path::value_type) + 256;
    impl_->disk_metadata -= std::min(impl_->disk_metadata, cost);
    return true;
  });
  ++impl_->metrics.revision;
}
}  // namespace vecto::core
