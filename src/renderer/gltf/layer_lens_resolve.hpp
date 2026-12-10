#pragma once
#include "include/core/SkImage.h"
#include "vecto/core/resource_budget.hpp"
#include <cstdint>
namespace vecto::core { enum class EvaluationQuality : std::uint8_t; }
#include <memory>
class GrRecordingContext;
namespace vecto::solid { struct SolidFrameInput; }
namespace vecto::renderer::gltf {
// UI-owned sequential lens resolve. Each ideal request reuses the same preview
// worker and backing size; only the final raw-film image enters the body program.
struct LensReceiverImages final {sk_sp<SkImage> prefix;};
class LayerLensResolve final {
 public:
  LayerLensResolve(const solid::SolidFrameInput&, GrRecordingContext*, const core::ResourceBudget&,
                   core::EvaluationQuality, unsigned retained_width=0, unsigned retained_height=0, LensReceiverImages receivers = {});
  ~LayerLensResolve();
  [[nodiscard]] unsigned width() const;
  [[nodiscard]] unsigned height() const;
  [[nodiscard]] bool complete() const;
  [[nodiscard]] std::shared_ptr<const solid::SolidFrameInput> request(const solid::SolidFrameInput&) const;
  void accept(const sk_sp<SkImage>&);
  [[nodiscard]] sk_sp<SkImage> image() const;
  // Signed ideal-domain prefix for the current submitted level; null means transparent.
  [[nodiscard]] sk_sp<SkImage> prefix_image() const;
 private:
  struct State;
  std::unique_ptr<State> state_;
};
}
