#pragma once
#include "include/core/SkImage.h"
#include "vecto/core/resource_budget.hpp"
#include <memory>
#include <functional>
#include <string>
namespace vecto::solid {struct SolidFrameInput;struct CatcherShadowSet;}
namespace vecto::renderer::gltf {
// UI-owned mailbox. A single producer owns the native scene and Filament engine.
class LayerPreview final {
 public:
  LayerPreview(unsigned,unsigned,const core::ResourceBudget&,std::function<void()> ready={});
  ~LayerPreview();
  void submit(std::shared_ptr<const solid::SolidFrameInput>);
  bool pump();
  sk_sp<SkImage> image() const;
  // The catcher shadow sources the shown image's frame was rendered with (null: none).
  std::shared_ptr<const solid::CatcherShadowSet> catcher_shadows() const;
  bool ready() const;
  std::string error() const;
  // Non-fatal note of the last rendered frame, e.g. "Displacement detail limited by memory:
  // 2.6 px" (LayerSession::dicing_notice); empty when there is none.
  std::string notice() const;
  void stop();
  bool stopped() const;
 private:
  struct State;
  std::unique_ptr<State> state_;
};
}
