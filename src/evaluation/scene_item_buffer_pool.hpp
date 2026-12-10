#pragma once

#include "vecto/core/evaluator.hpp"

#include <array>
#include <mutex>

namespace vecto::core {

// Keep only empty array capacity. Geometry and appearance ownership ends with
// the last published snapshot, even when its allocation can serve another frame.
class SceneItemBufferPool final : public std::enable_shared_from_this<SceneItemBufferPool> {
 public:
  using Items = EvaluatedSharedVector<DrawItem>;
  using Storage = Items::Storage;

  [[nodiscard]] Items acquire(std::size_t capacity) {
    std::unique_ptr<Storage> storage;
    {
      std::lock_guard lock(mutex_);
      auto chosen = buffers_.end();
      for (auto slot = buffers_.begin(); slot != buffers_.end(); ++slot) {
        if (!*slot) continue;
        if (chosen == buffers_.end() ||
            ((*slot)->capacity() >= capacity &&
             ((*chosen)->capacity() < capacity || (*slot)->capacity() < (*chosen)->capacity())) ||
            ((*chosen)->capacity() < capacity && (*slot)->capacity() > (*chosen)->capacity()))
          chosen = slot;
      }
      if (chosen != buffers_.end()) {
        storage = std::move(*chosen);
        retained_bytes_ -= storage->capacity() * sizeof(DrawItem);
      }
    }
    if (!storage) storage = std::make_unique<Storage>();
    storage->reserve(capacity);
    return Items{std::shared_ptr<Storage>{storage.release(),
        [owner = weak_from_this()](Storage* released) {
          std::unique_ptr<Storage> empty(released);
          empty->clear();
          if (auto pool = owner.lock()) pool->recycle(std::move(empty));
        }}};
  }

 private:
  void recycle(std::unique_ptr<Storage> storage) {
    const auto bytes = storage->capacity() * sizeof(DrawItem);
    if (!bytes || bytes > maximum_bytes) return;
    std::lock_guard lock(mutex_);
    if (bytes > maximum_bytes - retained_bytes_) return;
    for (auto& slot : buffers_) if (!slot) {
      retained_bytes_ += bytes;
      slot = std::move(storage);
      return;
    }
  }

  static constexpr std::size_t maximum_bytes = 8 * 1024 * 1024;
  std::array<std::unique_ptr<Storage>, 2> buffers_;
  std::size_t retained_bytes_{};
  std::mutex mutex_;
};

} // namespace vecto::core
