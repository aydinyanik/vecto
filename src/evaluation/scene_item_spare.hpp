#pragma once

// Lets an evaluator update single items of a published scene without copying its item list.
//
// A published snapshot shares the scene's item storage, so writing one item copies every
// item first (copy on write). The storage the evaluator wrote before that one holds the same
// items except those written since. Once every snapshot has released it, begin_update()
// copies only those items into it and makes it the scene's storage; the published storage
// takes its place as the spare.
//
// The result is the list a full copy would give, because neither storage can change
// unnoticed. A storage with more than one holder is never written in place:
// EvaluatedSharedVector copies first. This object holds the spare, and between updates it
// also holds the scene's storage (seal()). Other code that writes the scene's items
// therefore writes a copy, the scene no longer holds the sealed storage, and the next update
// starts again from a full copy.

#include "vecto/core/evaluator.hpp"

#include <cstddef>
#include <memory>
#include <vector>

namespace vecto::core {

class SceneItemSpare final {
 public:
  using Items = EvaluatedSharedVector<DrawItem>;
  using Storage = Items::Storage;

  // Gives `items` a storage no snapshot sees, with the same items, and returns it. Report
  // every index written to it with written(), then call seal() before any other code can
  // reach the list.
  [[nodiscard]] Storage& begin_update(Items& items);
  void written(std::size_t index);
  void seal(const Items& items);

  // Releases both storages, as when the scene is rebuilt. The next update copies.
  void reset() noexcept;

 private:
  // Updates left unsealed after other code replaced the sealed storage twice in a row.
  // While other code writes the items after every update, sealing would make that write
  // copy the list as well.
  static constexpr int unsealed_updates_after_break = 64;

  // Equal to the scene's storage except at differing_.
  std::shared_ptr<Storage> spare_;
  // The scene's storage after the last update. Holding it keeps it from being written in place.
  std::shared_ptr<Storage> sealed_;
  std::vector<std::size_t> differing_;
  int unsealed_updates_{};
  bool broken_before_{};
};

}  // namespace vecto::core
