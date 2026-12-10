#pragma once
#include "include/core/SkImage.h"
#include "vecto/core/resource_budget.hpp"
#include <memory>
class GrRecordingContext;
namespace vecto::solid {struct SolidFrameInput;}
namespace vecto::renderer::gltf {
// Bounded GPU participant records; composition applies authored opacity once.
class LayerParticipantResolve final {
 public:
  static bool needed(const solid::SolidFrameInput&);
  LayerParticipantResolve(const solid::SolidFrameInput&,sk_sp<SkImage> prefix,GrRecordingContext*,const core::ResourceBudget&);
  ~LayerParticipantResolve();
  std::shared_ptr<const solid::SolidFrameInput> request() const;
  void accept(const sk_sp<SkImage>&);
  bool complete() const;
  // Current mean after at least one complete capture; complete() marks settlement.
  sk_sp<SkImage> image() const;
 private:
  struct State;std::unique_ptr<State> state_;
};
}
