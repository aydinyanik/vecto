#pragma once
#include "compact_appearance_color_control.hpp"
#include "vecto/core/appearance.hpp"
#include "vecto/core/editor_services.hpp"
#include "component_animation_controls.hpp"
#include "../numeric_field.hpp"

namespace vecto::ui::windows {
class FreeformGradientControls final : public QWidget {
 public:
  using Target = std::function<std::optional<core::AppearanceEntrySelection>()>;
  FreeformGradientControls(core::EditorServices&, Target, std::function<void()> changed,
      std::function<void()> preview, std::function<void(QString)> failed, QWidget*);
  ~FreeformGradientControls() override;
  void refresh();
 private:
  std::vector<core::FreeformGradientPoint> points(bool selected_only) const;
  std::vector<core::AnimationPropertyAddress> addresses(std::string_view) const;
  bool begin();
  void end(bool cancel = false);
  void edited(const core::ActionResult&);
  void editNumber(std::string_view, double);
  void editColor(core::Color, bool rgb_only = false);
  core::EditorServices& editor_;
  Target target_;
  std::function<void()> changed_, preview_;
  std::function<void(QString)> failed_;
  std::optional<core::AppearanceEntrySelection> current_, gesture_target_;
  std::vector<core::FreeformGradientPoint> gesture_points_;
  QListWidget* list_{};
  CompactAppearanceColorControl* color_{};
  std::array<ui::ScrubbableDoubleSpinBox*, 3> numbers_{};
  QPushButton *add_{}, *remove_{};
  QLabel* status_{};
  std::vector<AnimationKeyButton*> keys_;
  bool refreshing_{}, active_{};
};
}
