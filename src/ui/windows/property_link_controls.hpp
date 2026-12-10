#pragma once

#include "vecto/core/editor_services.hpp"
#include "vecto/core/property_link.hpp"
#include "object_reference_picker.hpp"

#include <QtWidgets/QWidget>

#include <functional>
#include <vector>

class QComboBox;
class QPushButton;

namespace vecto::ui::windows {

class AnimationKeyButton;
class MixedStateCheckBox;

// The Link section of a Node FX card (LINK-001): the source object (shared sampler),
// its property, how the mapped value composes, the keyable Active switch that
// overrides the link, Reset Offset and Disconnect. Edits apply to every link in
// `links()` (the matching links across a multi-selection).
class PropertyLinkControls final : public QWidget {
 public:
  PropertyLinkControls(core::EditorServices& editor, std::function<std::vector<core::NodeGraphRef>()> links,
                       std::function<void()> changed, std::function<void(QString)> failed, QWidget* parent = nullptr);
  void refresh();

 private:
  void apply(const core::ActionResult& result);
  [[nodiscard]] std::vector<core::AnimationPropertyAddress> enabled_addresses() const;

  core::EditorServices& editor_;
  std::function<std::vector<core::NodeGraphRef>()> links_;
  std::function<void()> changed_;
  std::function<void(QString)> failed_;
  ObjectReferencePicker* source_{};
  QComboBox* property_{};
  QComboBox* mode_{};
  QWidget* mode_row_{};
  MixedStateCheckBox* active_{};
  AnimationKeyButton* active_key_{};
  QPushButton* reset_{};
  bool refreshing_{};
};

}  // namespace vecto::ui::windows
