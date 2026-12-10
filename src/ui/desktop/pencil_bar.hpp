#pragma once
// The Pencil, Knife, Blob Brush and Twirl tools' context toolbar (stabilizer, smoothness,
// sculpt, close path; the Knife's initial cut width; the Blob Brush size, color
// and merge scope; the Twirl size, rate, detail and simplify), and the floating canvas bar that cleans up or recognizes
// shapes in the selected paths (or cleans up only the selected points).
#include "desktop_shell.hpp"

#include "vecto/core/color.hpp"
#include "vecto/core/document_value_types.hpp"

#include <QtWidgets/QFrame>
#include <QtWidgets/QScrollArea>

#include <optional>
#include <utility>

class QCheckBox;
class QComboBox;
class QLabel;
class QPushButton;
namespace vecto::ui { class ScrubbableDoubleSpinBox; }
namespace vecto::ui::windows { class CompactAppearanceColorControl; }

namespace vecto_desktop {

class PencilBar final : public QScrollArea {
 public:
  PencilBar(DesktopShell& shell, QWidget* parent);

  void sync(bool pencil_active, bool knife_active, bool blob_active, bool twirl_active);
  // The brush takes the Fill color of the selected path it could merge into, whenever the
  // selection or that Fill changes, so painting continues in that color. A color picked
  // here afterwards stays until the selection or its Fill changes again.
  void follow_selected_fill(std::optional<std::pair<vecto::core::Uuid, vecto::core::Color>> fill);

  [[nodiscard]] vecto::ui::ScrubbableDoubleSpinBox* knife_width() const noexcept { return knife_width_; }
  [[nodiscard]] QCheckBox* stabilizer_enabled() const noexcept { return pencil_stabilizer_enabled_; }
  [[nodiscard]] QComboBox* stabilizer_mode() const noexcept { return pencil_stabilizer_mode_; }
  [[nodiscard]] vecto::ui::ScrubbableDoubleSpinBox* lazy_radius() const noexcept { return pencil_lazy_radius_; }
  [[nodiscard]] vecto::ui::ScrubbableDoubleSpinBox* smoothness() const noexcept { return pencil_smoothness_; }
  [[nodiscard]] QCheckBox* sculpt() const noexcept { return pencil_sculpt_; }
  [[nodiscard]] QCheckBox* close_path() const noexcept { return pencil_close_path_; }
  [[nodiscard]] vecto::ui::ScrubbableDoubleSpinBox* blob_size() const noexcept { return blob_size_; }
  [[nodiscard]] vecto::ui::windows::CompactAppearanceColorControl* blob_color() const noexcept { return blob_color_; }
  [[nodiscard]] QCheckBox* blob_lock_selection() const noexcept { return blob_lock_selection_; }
  [[nodiscard]] QCheckBox* blob_pressure() const noexcept { return blob_pressure_; }

 private:
  vecto::ui::windows::ProductCanvas* canvas_;
  vecto::ui::ScrubbableDoubleSpinBox* knife_width_{};
  vecto::ui::ScrubbableDoubleSpinBox* blob_size_{};
  vecto::ui::windows::CompactAppearanceColorControl* blob_color_{};
  QCheckBox *blob_lock_selection_{}, *blob_pressure_{};
  vecto::core::Color blob_color_start_{};
  vecto::ui::ScrubbableDoubleSpinBox *twirl_size_{}, *twirl_rate_{}, *twirl_detail_{}, *twirl_simplify_{};
  std::optional<std::pair<vecto::core::Uuid, vecto::core::Color>> followed_fill_;
  vecto::ui::ScrubbableDoubleSpinBox *pencil_lazy_radius_{}, *pencil_smoothness_{};
  QComboBox* pencil_stabilizer_mode_{};
  QCheckBox *pencil_stabilizer_enabled_{}, *pencil_sculpt_{}, *pencil_close_path_{};
};

class PencilCleanupBar final : public QFrame {
 public:
  PencilCleanupBar(DesktopShell& shell, QWidget* parent);

  // Shown while the Pencil, Blob Brush or Node tool is active with a path selected; Apply needs
  // a path as the primary. With anchors selected only their runs are cleaned up. Blob outlines
  // skip shape recognition so they stay mergeable paths; the Node tool edits points only.
  void sync(bool path_selected, bool primary_is_path, bool recognize_shapes, bool points_selected);

  [[nodiscard]] vecto::ui::ScrubbableDoubleSpinBox* amount() const noexcept { return pencil_cleanup_; }
  [[nodiscard]] QPushButton* apply_button() const noexcept { return pencil_cleanup_apply_; }

 private:
  // The Angle when Keep Corners is on.
  [[nodiscard]] std::optional<double> corner_angle() const;

  vecto::ui::windows::ProductCanvas* canvas_;
  QLabel* title_{};
  vecto::ui::ScrubbableDoubleSpinBox* pencil_cleanup_{};
  QPushButton* pencil_cleanup_apply_{};
  QCheckBox* keep_corners_{};
  vecto::ui::ScrubbableDoubleSpinBox* corner_angle_{};
  QPushButton* recognize_shapes_{};
};

}  // namespace vecto_desktop
