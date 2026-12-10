#include "vecto/core/document_index.hpp"

namespace vecto::core::detail {

void DocumentIndex::add(IndexedKind kind, Uuid key, std::size_t position) {
  const auto stored = static_cast<std::uint32_t>(position);
  if (kind == IndexedKind::appearance) {
    if (!appearances_.try_emplace(key, stored).second) duplicates_ = true;
    return;
  }
  const auto [found, inserted] = objects_.try_emplace(key, Entry{stored, kind});
  if (inserted) return;
  duplicates_ = true;
  if (kind <= found->second.kind) found->second = Entry{stored, kind};
}

void DocumentIndex::remove(IndexedKind kind, Uuid key) noexcept {
  if (duplicates_) { stale_ = true; return; }
  if (kind == IndexedKind::appearance) { appearances_.erase(key); return; }
  const auto found = objects_.find(key);
  if (found != objects_.end() && found->second.kind == kind) objects_.erase(found);
}

void DocumentIndex::move(IndexedKind kind, Uuid key, std::size_t position) noexcept {
  if (duplicates_) { stale_ = true; return; }
  const auto stored = static_cast<std::uint32_t>(position);
  if (kind == IndexedKind::appearance) {
    if (const auto found = appearances_.find(key); found != appearances_.end()) found->second = stored;
    return;
  }
  const auto found = objects_.find(key);
  if (found != objects_.end() && found->second.kind == kind) found->second.position = stored;
}

}  // namespace vecto::core::detail
