#pragma once

#include "object_reference_picker.hpp"
#include "component_animation_controls.hpp"
#include "property_reset.hpp"
#include "mixed_value_widgets.hpp"
#include "vecto/core/editor_types.hpp"

#include <QtCore/QSignalBlocker>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QVBoxLayout>
#include <QtWidgets/QWidget>

#include <algorithm>
#include <functional>
#include <utility>
#include <vector>

namespace vecto::ui::windows {

class InstanceControls final : public QWidget {
 public:
  InstanceControls(core::EditorServices& editor,
                   std::function<std::optional<core::Uuid>(QPoint)> object_at,
                   std::function<void()> changed,
                   std::function<void(QString)> failed,
                   QWidget* parent = nullptr);

  void refresh();

 private:
  [[nodiscard]] std::vector<core::Uuid> selected_instances() const;

  void finish(const core::ActionResult& result);

  core::EditorServices& editor_;
  std::function<void()> changed_;
  std::function<void(QString)> failed_;
  AuthoredControlBindings reference_bindings_;
  ObjectReferencePicker* source_{};
  QPushButton* make_master_{};
  QPushButton* reset_overrides_{};
  QPushButton* clear_inactive_{};
  QLabel* summary_{};
  bool refreshing_{};
};

}  // namespace vecto::ui::windows
