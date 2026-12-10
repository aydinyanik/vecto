#pragma once

#include <memory>

#include "vecto/core/document_value_types.hpp"

namespace vecto::core {

struct InstanceOverrideOverlays;

// An evaluator's INSTANCE-002 override overlays (instance_override_overlay.hpp). A
// copy starts empty, so concurrent evaluator lanes never share its scratch document.
class InstanceOverlaysSlot final {
 public:
  InstanceOverlaysSlot();
  ~InstanceOverlaysSlot();
  InstanceOverlaysSlot(const InstanceOverlaysSlot&) noexcept;
  InstanceOverlaysSlot& operator=(const InstanceOverlaysSlot&) noexcept;
  InstanceOverlaysSlot(InstanceOverlaysSlot&&) noexcept;
  InstanceOverlaysSlot& operator=(InstanceOverlaysSlot&&) noexcept;
  [[nodiscard]] InstanceOverrideOverlays& get();
  // Its shared Instance replays follow the subtree cache (instance_override_overlay.hpp).
  void clear() noexcept;
  void drop_replays(const Uuid& source);

 private:
  std::unique_ptr<InstanceOverrideOverlays> value;
};

}  // namespace vecto::core
