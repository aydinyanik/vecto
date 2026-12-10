#pragma once

#include "vecto/core/canonical_path.hpp"
#include "vecto/core/content_fingerprint.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace vecto::core {

// Estimated retained bytes of a canonical path, for cache byte budgets.
[[nodiscard]] inline std::size_t canonical_path_bytes(const CanonicalPath& path) noexcept {
  return sizeof(CanonicalPath) + path.elements.capacity() * sizeof(PathElement) +
         path.cubic_sources.capacity() * sizeof(CubicSourceSpan) +
         path.selections.capacity() * (sizeof(EvaluatedSelection) + 48) +
         path.point_anchors.capacity() * (sizeof(PointAnchorSource) + 40) +
         path.contour_sources.capacity() * (sizeof(PathContourSource) + 40);
}

// A bounded cache keyed by content fingerprints. Every entry records its owner
// (so pruning can drop entries of deleted objects), an eviction group (entries
// are capped per group, e.g. per modifier), a recency sequence and an
// estimated size in bytes.
template <class Value>
class FingerprintCache final {
public:
  struct Entry final {
    Value value;
    std::string owner;
    ContentFingerprint group;
    std::uint64_t sequence{};
    std::size_t bytes{};
  };

  // Returns the cached value and marks it most recently used, or null.
  [[nodiscard]] Value* find(const ContentFingerprint& key) noexcept {
    const auto found = entries_.find(key);
    if (found == entries_.end()) return nullptr;
    found->second.sequence = ++sequence_;
    return &found->second.value;
  }

  // Returns the cached value without marking it used, or null. Concurrent callers may peek while
  // nobody modifies the cache; they record hits and replay them with touch() afterwards.
  [[nodiscard]] const Value* peek(const ContentFingerprint& key) const noexcept {
    const auto found = entries_.find(key);
    return found == entries_.end() ? nullptr : &found->second.value;
  }

  // Marks an entry most recently used, as find() does.
  void touch(const ContentFingerprint& key) noexcept { (void)find(key); }

  Value& insert(const ContentFingerprint& key, std::string owner, ContentFingerprint group,
                std::size_t bytes, Value value) {
    if (const auto found = entries_.find(key); found != entries_.end()) erase(found);
    auto& entry = entries_.emplace(key, Entry{std::move(value), std::move(owner), group,
                                              ++sequence_, bytes}).first->second;
    try {
      groups_[group].push_back(key);
    } catch (...) {
      // The value is not adopted until both indexes and the byte count agree.
      if (const auto keys = groups_.find(group);
          keys != groups_.end() && keys->second.empty()) {
        groups_.erase(keys);
      }
      entries_.erase(key);
      throw;
    }
    bytes_ += bytes;
    return entry.value;
  }

  template <class Predicate>
  void erase_if(Predicate predicate) {
    for (auto entry = entries_.begin(); entry != entries_.end();)
      entry = predicate(entry->first, entry->second) ? erase(entry) : std::next(entry);
  }

  // Evicts the group's least recently used entries until at most `limit` remain.
  void cap_group(const ContentFingerprint& group, std::size_t limit) {
    const auto keys = groups_.find(group);
    while (keys != groups_.end() && keys->second.size() > limit) {
      const auto oldest = std::ranges::min_element(keys->second, {}, [&](const auto& key) {
        return entries_.at(key).sequence;
      });
      erase(entries_.find(*oldest));
    }
  }

  // Keeps at most `limit` entries and `byte_budget` bytes. When either is
  // exceeded, evicts least recently used entries down to 7/8 of the limit and
  // 3/4 of the budget, so the sort is amortized over many inserts.
  void cap(std::size_t limit, std::size_t byte_budget) {
    if (entries_.size() <= limit && bytes_ <= byte_budget) return;
    std::vector<std::pair<std::uint64_t, ContentFingerprint>> order;
    order.reserve(entries_.size());
    for (const auto& [key, entry] : entries_) order.emplace_back(entry.sequence, key);
    std::ranges::sort(order, {}, &std::pair<std::uint64_t, ContentFingerprint>::first);
    // Only the exceeded bound is trimmed below its limit.
    const auto entry_target = entries_.size() > limit ? limit - limit / 8 : entries_.size();
    const auto byte_target = bytes_ > byte_budget ? byte_budget - byte_budget / 4 : bytes_;
    // The newest entry is never evicted, so a just-inserted value stays valid.
    for (std::size_t index = 0; index + 1 < order.size(); ++index) {
      if (entries_.size() <= entry_target && bytes_ <= byte_target) break;
      erase(entries_.find(order[index].second));
    }
  }

  // Inserts a value, then applies the group cap and the overall bounds. The
  // returned reference stays valid: neither cap evicts the newest entry.
  Value& insert_bounded(const ContentFingerprint& key, std::string owner, ContentFingerprint group,
                        std::size_t bytes, Value value, std::size_t group_limit,
                        std::size_t limit, std::size_t byte_budget) {
    auto& inserted = insert(key, std::move(owner), group, bytes, std::move(value));
    cap_group(group, std::max<std::size_t>(group_limit, 1));
    cap(limit, byte_budget);
    return inserted;
  }

  void clear() noexcept { entries_.clear(); groups_.clear(); bytes_ = 0; }
  [[nodiscard]] std::size_t size() const noexcept { return entries_.size(); }
  [[nodiscard]] std::size_t bytes() const noexcept { return bytes_; }
  [[nodiscard]] std::size_t group_size(const ContentFingerprint& group) const noexcept {
    const auto found = groups_.find(group);
    return found == groups_.end() ? 0 : found->second.size();
  }

private:
  using Map = std::unordered_map<ContentFingerprint, Entry, ContentFingerprintHash>;
  typename Map::iterator erase(typename Map::iterator entry) {
    if (const auto keys = groups_.find(entry->second.group); keys != groups_.end()) {
      // erase_if rather than erase: MSVC's vectorized std::remove rejects the
      // trivially comparable 16-byte fingerprint under clang-cl.
      const auto& key = entry->first;
      std::erase_if(keys->second, [&key](const ContentFingerprint& candidate) {
        return candidate == key;
      });
      if (keys->second.empty()) groups_.erase(keys);
    }
    bytes_ -= entry->second.bytes;
    return entries_.erase(entry);
  }

  Map entries_;
  std::unordered_map<ContentFingerprint, std::vector<ContentFingerprint>, ContentFingerprintHash> groups_;
  std::uint64_t sequence_{};
  std::size_t bytes_{};
};

// The fingerprint of an owner id, for caches grouped per object.
[[nodiscard]] inline ContentFingerprint owner_group(std::string_view owner) noexcept {
  ContentHasher hasher;
  hasher << owner;
  return hasher.finish();
}

}  // namespace vecto::core
