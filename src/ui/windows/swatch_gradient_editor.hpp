#pragma once

#include "compact_appearance_color_control.hpp"
#include "gradient_ramp_control.hpp"
#include "vecto/core/editor_types.hpp"

#include <QtWidgets/QFrame>
#include <QtWidgets/QLabel>

#include <functional>
#include <vector>

namespace vecto::ui {
class ScrubbableDoubleSpinBox;
}

namespace vecto::ui::windows {

class AnimationKeyButton;

// SWATCH-002 gradient swatch editor (panel Edit / double-click). Edits the
// swatch's stops through the shared animation foundation: stop color and position
// key buttons, Auto Key, active tracks and color-swatch links on stops. Every
// linked owner follows; each keeps its own gradient type and geometry.
class GradientSwatchEditor final : public QFrame {
 public:
  GradientSwatchEditor(core::EditorServices& editor, core::Uuid swatch, std::function<void()> changed,
                       std::function<void(QString)> failed, QWidget* parent = nullptr);
  ~GradientSwatchEditor() override;
  [[nodiscard]] const core::Uuid& swatch() const noexcept { return swatch_; }
  // Shows the swatch's stops at the current frame; closes when the swatch is gone.
  void refresh();

 private:
  void refresh_details();
  [[nodiscard]] std::vector<core::GradientStop> base_stops() const;
  [[nodiscard]] std::vector<core::AnimationPropertyAddress> stop_addresses(std::string_view field) const;
  bool begin();
  void finish();
  void cancel();
  void report(const core::ActionResult& result);
  void edit_stops(std::vector<core::GradientStop> stops, const char* label);

  core::EditorServices& editor_;
  core::Uuid swatch_;
  std::function<void()> changed_;
  std::function<void(QString)> failed_;
  QLabel* title_{};
  GradientRampControl* ramp_{};
  CompactAppearanceColorControl* color_{};
  ui::ScrubbableDoubleSpinBox *location_{}, *midpoint_{};
  QComboBox* interpolation_{};
  std::vector<AnimationKeyButton*> keys_;
  core::Uuid selected_;
  bool refreshing_{};
  bool own_transaction_{};
};

}  // namespace vecto::ui::windows
