#pragma once
// The Point Cloud tool's floating canvas bar: the manual brush's type, strength,
// flow, value randomness and spacing (tool preferences, not document state).
#include "desktop_shell.hpp"

#include "vecto/core/point_cloud.hpp"

#include <QtWidgets/QFrame>

#include <optional>

class QComboBox;
namespace vecto::ui { class ScrubbableDoubleSpinBox; }

namespace vecto_desktop {

class PointCloudBar final : public QFrame {
 public:
  PointCloudBar(DesktopShell& shell, QWidget* parent);

  // Shows the canvas brush; true when its type changed, which changes the bar's width.
  bool refresh();

 private:
  DesktopShell& shell_;
  vecto::ui::windows::ProductCanvas* canvas_;
  QComboBox* point_cloud_brush_mode_{};
  vecto::ui::ScrubbableDoubleSpinBox *point_cloud_strength_{}, *point_cloud_flow_{},
      *point_cloud_value_randomness_{}, *point_cloud_spacing_{};
  QWidget* point_cloud_spacing_group_{};
  // The brush before the current quick field edit, restored when it is cancelled.
  std::optional<vecto::core::PointCloudBrushSettings> point_cloud_quick_edit_start_;
};

}  // namespace vecto_desktop
