#pragma once
#include "../numeric_field_factory.hpp"
#include "edit_gesture.hpp"
#include "component_animation_controls.hpp"
#include "property_reset.hpp"
#include "vecto/core/composition_time.hpp"
#include "mixed_value_widgets.hpp"
#include <QtWidgets/QVBoxLayout>
#include <QtWidgets/QPushButton>
#include <array>
namespace vecto::ui::windows {
class CompositionControls final : public QWidget {
 public:
  CompositionControls(core::EditorServices& editor, std::function<void()> changed, std::function<void()> preview,
      std::function<void(QString)> error,
      std::function<void(const core::Uuid&)> frame_source = {});
  void refresh();
 private:
  std::vector<core::Uuid> placements() const;
  void done(const core::ActionResult& result);
  void submit(std::string property,core::PropertyValue value,bool commit);
  void finish();
  core::EditorServices& editor_;std::function<void()> changed_,preview_;std::function<void(QString)> error_;
  std::function<void(const core::Uuid&)> frame_source_;
  std::array<ui::ScrubbableDoubleSpinBox*,core::kCompositionNumbers.size()> numbers_{};
  std::array<MixedStateCheckBox*,2> flags_{};QComboBox* source_{};QComboBox* mode_{};QLabel* time_{};
  QStringList source_names_,source_ids_;std::vector<QPushButton*> commands_;AuthoredControlBindings bindings_;bool refreshing_{};
  EditGesture gesture_{editor_,[this](QString message){error_(std::move(message));},[this](const core::ActionResult& result){done(result);}};
};
} // namespace vecto::ui::windows
