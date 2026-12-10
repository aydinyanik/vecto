#pragma once

#include <memory>
#include <mutex>
#include <utility>

namespace vecto::core {

struct NodeReads;  // unrendered_objects.cpp

// A Document's latest scan of which nodes other records reference. Copies share the scan; a
// Document replaces only its own, also from const access on several threads.
class NodeReadsSlot final {
 public:
  NodeReadsSlot() = default;
  NodeReadsSlot(const NodeReadsSlot& other) : value_(other.get()) {}
  NodeReadsSlot(NodeReadsSlot&& other) noexcept : NodeReadsSlot(std::as_const(other)) {}
  NodeReadsSlot& operator=(const NodeReadsSlot& other) {
    if (this != &other) set(other.get());
    return *this;
  }
  NodeReadsSlot& operator=(NodeReadsSlot&& other) noexcept { return *this = std::as_const(other); }
  ~NodeReadsSlot() = default;
  [[nodiscard]] std::shared_ptr<const NodeReads> get() const {
    std::lock_guard lock(mutex_);
    return value_;
  }
  void set(std::shared_ptr<const NodeReads> value) const {
    std::lock_guard lock(mutex_);
    value_ = std::move(value);
  }

 private:
  mutable std::mutex mutex_;
  mutable std::shared_ptr<const NodeReads> value_;
};

}  // namespace vecto::core
