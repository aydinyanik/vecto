#pragma once
// The context toolbar's Transform control: flips and rotations of the selection,
// each previewed while hovered.
#include "alignment_control.hpp"

#include <QtWidgets/QFrame>

#include <array>
#include <cstddef>

class QLabel;
class QMenu;
class QToolButton;
namespace vecto::ui::windows { class AlignmentPreviewButton; }

namespace vecto_desktop {

class TransformControl final : public QFrame {
 public:
  TransformControl(DesktopShell& shell, QWidget* parent);

  // Enables the operations the number of selected hierarchy roots allows.
  void sync(std::size_t selected_roots);

  [[nodiscard]] QToolButton* button() const noexcept { return transform_button_; }
  [[nodiscard]] QToolButton* menu_button() const noexcept { return transform_menu_button_; }
  [[nodiscard]] QMenu* menu() const noexcept { return transform_menu_; }
  [[nodiscard]] std::array<PreviewCommand, 4> menu_commands() const;

 private:
  void sync_panels();
  void show_status(const QString& message) { shell_.show_status(message); }

  DesktopShell& shell_;
  vecto::core::EditorServices& editor_;
  vecto::ui::windows::ProductCanvas* canvas_;
  QToolButton *transform_button_{}, *transform_menu_button_{};
  QMenu* transform_menu_{};
  std::array<vecto::ui::windows::AlignmentPreviewButton*, 4> transform_buttons_{};
  // Convert to 3D Spline and Flatten to Path, with their section heading.
  vecto::ui::windows::AlignmentPreviewButton* convert_spline_button_{};
  vecto::ui::windows::AlignmentPreviewButton* flatten_spline_button_{};
  QFrame* spline_separator_{};
  QLabel* spline_label_{};
  vecto::ui::windows::AlignmentPreviewButton* transform_preview_button_{};
};

}  // namespace vecto_desktop
