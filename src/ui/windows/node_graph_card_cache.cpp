#include "node_graph_card_cache.hpp"

namespace vecto::ui::windows {
void NodeGraphCardCache::erase(const void* key) {
  const auto found = entries_.find(key);
  if (found == entries_.end()) return;
  bytes_ -= static_cast<std::size_t>(found->second.image.sizeInBytes());
  recent_.erase(found->second.recent); entries_.erase(found);
}
QImage* NodeGraphCardCache::acquire(const void* key, QSize size, std::function<void()> invalidated) {
  constexpr std::size_t budget = 16 * 1024 * 1024, maximum_card = 4 * 1024 * 1024;
  const auto bytes = std::size_t(std::max(0, size.width())) * std::size_t(std::max(0, size.height())) * 4;
  if (size.isEmpty() || bytes > maximum_card) { erase(key); return nullptr; }
  if (auto found = entries_.find(key); found != entries_.end()) {
    if (found->second.image.size() == size) {
      recent_.splice(recent_.begin(), recent_, found->second.recent); return &found->second.image;
    }
    erase(key);
  }
  while (bytes_ + bytes > budget && !recent_.empty()) {
    const auto oldest = recent_.back(); auto notify = entries_.at(oldest).invalidated;
    erase(oldest); notify();
  }
  QImage image(size, QImage::Format_ARGB32_Premultiplied);
  if (image.isNull()) return nullptr;
  image.fill(Qt::transparent); recent_.push_front(key);
  bytes_ += static_cast<std::size_t>(image.sizeInBytes());
  auto& entry = entries_.emplace(key, Entry{std::move(image), recent_.begin(), std::move(invalidated)}).first->second;
  entry.invalidated(); return &entry.image;
}
}
