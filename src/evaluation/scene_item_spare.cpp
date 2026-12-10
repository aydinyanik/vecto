#include "scene_item_spare.hpp"

#include <atomic>
#include <utility>

namespace vecto::core {

SceneItemSpare::Storage& SceneItemSpare::begin_update(Items& items) {
  auto current = items.storage();
  const bool sealed = sealed_ != nullptr;
  const bool intact = sealed && current == sealed_;
  sealed_.reset();
  if (!intact) {
    // Something else replaced the storage: the spare no longer describes it.
    spare_.reset();
    differing_.clear();
    // Once is a seek or a rebuild between two updates. Twice in a row is other code
    // writing the items after every update.
    if (sealed && broken_before_) unsealed_updates_ = unsealed_updates_after_break;
  }
  if (sealed) broken_before_ = !intact;
  if (!current) return items.edit();

  // `current` and the scene's own handle are the only holders: no snapshot sees this
  // storage, so it is written in place and stays the spare's counterpart.
  if (current.use_count() == 2) {
    if (differing_.size() > current->size()) {
      spare_.reset();
      differing_.clear();
    }
    std::atomic_thread_fence(std::memory_order_acquire);
    return *current;
  }

  if (spare_ && spare_.use_count() == 1 && spare_->size() == current->size()) {
    // The last snapshot of the spare was released, possibly on another thread.
    std::atomic_thread_fence(std::memory_order_acquire);
    for (const auto index : differing_) (*spare_)[index] = (*current)[index];
    std::swap(spare_, current);
  } else {
    spare_ = std::exchange(current, std::make_shared<Storage>(*current));
  }
  differing_.clear();
  items = Items(current);
  return *current;
}

void SceneItemSpare::written(std::size_t index) {
  differing_.push_back(index);
}

void SceneItemSpare::seal(const Items& items) {
  if (unsealed_updates_ > 0) {
    --unsealed_updates_;
    spare_.reset();
    differing_.clear();
    return;
  }
  sealed_ = items.storage();
}

void SceneItemSpare::reset() noexcept {
  spare_.reset();
  sealed_.reset();
  differing_.clear();
}

}  // namespace vecto::core
