#pragma once
#include "vecto/core/appearance.hpp"
#include <QtWidgets/QBoxLayout>
#include <QtWidgets/QWidget>
#include <functional>

namespace vecto::ui::windows {

// Holds one effect's controls and builds them the first time an effect they
// handle is shown, so an inspector does not construct thousands of hidden
// widgets for effects nobody selected. Its layout slot keeps the controls at
// their authored position; build() lets idle time construct them ahead of use.
template <class Controls>
class LazyEffectControls final {
 public:
  using Handles = std::function<bool(core::EffectType)>;
  using Make = std::function<Controls*(QWidget* parent)>;

  void install(QBoxLayout& layout, QWidget& parent, Handles handles, Make make) {
    slot_ = new QVBoxLayout;
    slot_->setContentsMargins(0, 0, 0, 0);
    layout.addLayout(slot_);
    parent_ = &parent;
    handles_ = std::move(handles);
    make_ = std::move(make);
  }
  bool built() const { return controls_ != nullptr; }
  void build() {
    if (controls_ || !make_) return;
    controls_ = make_(parent_);
    controls_->hide();
    slot_->addWidget(controls_);
  }
  void setEffect(const core::EffectEntry* effect) {
    // Not yet installed while its owner's construction stage is pending.
    if (!controls_ && effect && handles_ && handles_(effect->type)) build();
    if (controls_) controls_->setEffect(effect);
  }
  bool gestureActive() const { return controls_ && controls_->gestureActive(); }
  // Null until built.
  Controls* get() const { return controls_; }

 private:
  QVBoxLayout* slot_{};
  QWidget* parent_{};
  Handles handles_;
  Make make_;
  Controls* controls_{};
};

}  // namespace vecto::ui::windows
