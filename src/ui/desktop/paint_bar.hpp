#pragma once
// The bar for painting: the shared brush's quick settings for one selected Paint
// Field (scalar influence), Paint Layer (raster ink and effects) or Weighted Rig
// Binding (Bone weights). Bone Weights docks in the upper toolbar row; the others
// float on the canvas, because their tools already fill that row.
#include "desktop_shell.hpp"

#include "../windows/paint_field_brush.hpp"
#include "vecto/core/color.hpp"

#include <QtWidgets/QFrame>

#include <optional>
#include <vector>

class QCheckBox;
class QComboBox;
class QHBoxLayout;
class QLabel;
class QMenu;
class QPushButton;
class QToolButton;
namespace vecto::ui { class ScrubbableDoubleSpinBox; }
namespace vecto::ui::windows { class CompactAppearanceColorControl; }

namespace vecto_desktop {

class PaintBar final : public QFrame {
 public:
  PaintBar(DesktopShell& shell, QWidget* parent);

  // Shows the shared brush for a Paint Layer (`layer`), a Weighted Rig Binding's
  // Bone weights (`weights`) or a Paint Field.
  void refresh(bool layer, bool weights = false);
  // Moves the bar to `host`, which keeps it hidden until it is next shown.
  void set_host(QWidget* host);

 protected:
  void enterEvent(QEnterEvent* event) override;

 private:
  using PaintFieldBrush = vecto::ui::windows::PaintFieldBrush;
  void sync_panels();
  void build_weight_controls(QHBoxLayout* row);
  void refresh_weight_controls();
  void assign_weights(const std::optional<vecto::core::Uuid>& selection);
  void show_weight_menu();

  DesktopShell& shell_;
  vecto::core::EditorServices& editor_;
  vecto::ui::windows::ProductCanvas* canvas_;
  QPushButton* paint_field_toggle_{};
  QComboBox* paint_field_mode_{};
  QComboBox* paint_field_overlay_{};
  // Bone Weights: the stroke mode (the shared brush's Paint, Erase or Blur), the
  // painted Bone and part, Mirror, and the one-shot commands in the Weights menu.
  QComboBox *weight_mode_{}, *weight_bone_{}, *weight_part_{};
  QPushButton* weight_mirror_{};
  QToolButton* weight_menu_button_{};
  QMenu* weight_menu_{};
  vecto::ui::ScrubbableDoubleSpinBox* weight_overlay_opacity_{};
  std::vector<vecto::core::Uuid> weight_parts_;
  // Paint Layer ink: the same Paint quick settings with a session color.
  QLabel* paint_field_title_{};
  vecto::ui::windows::CompactAppearanceColorControl* paint_layer_color_{};
  QCheckBox* paint_layer_aliased_{};
  // Protect Alpha of the painted layer: a document setting, not a brush preference.
  QPushButton* paint_layer_protect_alpha_{};
  // Paint Layer modes and their effect settings (tool preferences).
  QPushButton *paint_layer_snapshot_{}, *paint_layer_snapshot_clear_{};
  QComboBox *paint_layer_heal_type_{}, *paint_layer_heal_blend_{};
  QPushButton* paint_layer_heal_again_{};
  vecto::ui::ScrubbableDoubleSpinBox* paint_layer_heal_diffusion_{};
  QComboBox *paint_layer_mode_{}, *paint_layer_liquify_{}, *paint_layer_range_{}, *paint_layer_build_up_{};
  QCheckBox* paint_layer_sample_all_{};
  QCheckBox* paint_layer_clone_aligned_{};
  QCheckBox* paint_layer_through_pose_{};
  QComboBox* paint_layer_paint_on_{};  // a drawing's Lines / Color sublayers
  vecto::ui::ScrubbableDoubleSpinBox* paint_layer_blur_size_{};
  vecto::ui::ScrubbableDoubleSpinBox* paint_layer_clone_overlay_{};
  struct PaintFieldQuickField { vecto::ui::ScrubbableDoubleSpinBox* field; double PaintFieldBrush::*member; double scale; };
  std::vector<PaintFieldQuickField> paint_field_quick_fields_;
  struct PaintFieldQuickCheck { QCheckBox* check; bool PaintFieldBrush::*member; };
  std::vector<PaintFieldQuickCheck> paint_field_quick_checks_;
  struct PaintFieldPressureButton { QPushButton* button; bool PaintFieldBrush::*member; };
  std::vector<PaintFieldPressureButton> paint_field_pressure_buttons_;
};

}  // namespace vecto_desktop
