#pragma once

#include "compact_appearance_color_control.hpp"
#include "component_animation_controls.hpp"
#include "inspector_refresh.hpp"
#include "mixed_value_widgets.hpp"
#include "property_reset.hpp"
#include "../numeric_field_factory.hpp"
#include "edit_gesture.hpp"
#include <QtWidgets/QVBoxLayout>
#include <array>

namespace vecto::ui::windows {

// The same authored display fields serve generated and manually authored points.
class PointSourceDisplayControls final : public QWidget {
 public:
  PointSourceDisplayControls(core::EditorServices& editor, bool generated,
      std::function<void()> changed, std::function<void(QString)> failed,
      QWidget* parent = nullptr);

  void set_preview(std::function<void()> preview);
  void refresh();

 private:
  bool begin();
  void stream(const char* property, core::PropertyValue value);
  void commit();
  void cancel();
  void finish(const core::ActionResult& result);
  core::EditorServices& editor_;
  bool generated_{};
  std::string prefix_;
  std::function<void()> changed_, preview_;
  std::function<void(QString)> failed_;
  NumericField* size_{};
  MixedStateCheckBox* orientation_{};
  CompactAppearanceColorControl* color_{};
  std::vector<AnimationKeyButton*> keys_;
  bool refreshing_{};
  EditGesture gesture_{editor_, [this](QString message) { failed_(std::move(message)); },
      [this](const core::ActionResult& result) { finish(result); }};
};

}  // namespace vecto::ui::windows
