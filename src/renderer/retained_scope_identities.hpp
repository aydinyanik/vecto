#pragma once

#include "vecto/core/evaluator.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

namespace vecto::renderer {
struct Layer3DDrawProvider;

// Input identities for paint scopes (FX layers). A scope keeps its identity
// while its owner, item range, nested scopes and every member item stay the
// same (core::same_draw_item), so its cached effect raster survives edits
// elsewhere in the document. Its own filters and bounds are matched by the
// effect cache itself.
class RetainedScopeIdentities final {
 public:
  void clear() noexcept;
  void observe(const core::EvaluatedScene& scene,const Layer3DDrawProvider* = nullptr);
  // The identity for `scene.paint_scopes[scope]`; the scene's own paint
  // identity when `scene` is not the observed one.
  [[nodiscard]] std::shared_ptr<const std::uint8_t> identity(
      const core::EvaluatedScene& scene, std::size_t scope) const;

 private:
  struct Scope final {
    core::EvaluatedPaintScope scope;
    std::shared_ptr<const std::uint8_t> identity;
    std::uint64_t bodies{};
  };
  std::shared_ptr<const std::uint8_t> paint_identity_;  // the observed scene
  core::EvaluatedSharedVector<core::DrawItem> items_;
  std::vector<Scope> scopes_;
  std::uint64_t layer_identity_{};
};

}  // namespace vecto::renderer
