#pragma once
// The context toolbar's Align control: align to the selection or the artboard,
// distribute, and reset coordinates, each previewed while hovered.
#include "desktop_shell.hpp"

#include <QtWidgets/QFrame>

#include <array>
#include <cstddef>

class QMenu;
class QToolButton;
namespace vecto::ui::windows { class AlignmentPreviewButton; }

namespace vecto_desktop {

// An operation offered elsewhere (the canvas context menu) through its control's button.
struct PreviewCommand final {
  QString label;
  vecto::ui::windows::AlignmentPreviewButton* button{};
};

class AlignmentControl final : public QFrame {
 public:
  AlignmentControl(DesktopShell& shell, QWidget* parent);

  // Enables the operations the number of selected hierarchy roots allows.
  void sync(std::size_t selected_roots);

  [[nodiscard]] QToolButton* button() const noexcept { return alignment_button_; }
  [[nodiscard]] QToolButton* menu_button() const noexcept { return alignment_menu_button_; }
  [[nodiscard]] QMenu* menu() const noexcept { return alignment_menu_; }
  [[nodiscard]] std::array<PreviewCommand, 6> selection_commands() const;
  [[nodiscard]] std::array<PreviewCommand, 6> artboard_commands() const;
  [[nodiscard]] std::array<PreviewCommand, 4> distribute_commands() const;
  [[nodiscard]] vecto::ui::windows::AlignmentPreviewButton* reset_coordinates_button() const noexcept { return reset_coordinates_button_; }

 private:
  void sync_panels();
  void show_status(const QString& message) { shell_.show_status(message); }

  DesktopShell& shell_;
  vecto::core::EditorServices& editor_;
  vecto::ui::windows::ProductCanvas* canvas_;
  QToolButton *alignment_button_{}, *alignment_menu_button_{};
  QMenu* alignment_menu_{};
  std::array<vecto::ui::windows::AlignmentPreviewButton*, 6> align_selection_buttons_{};
  std::array<vecto::ui::windows::AlignmentPreviewButton*, 6> align_artboard_buttons_{};
  std::array<vecto::ui::windows::AlignmentPreviewButton*, 4> distribute_buttons_{};
  vecto::ui::windows::AlignmentPreviewButton* alignment_preview_button_{};
  vecto::ui::windows::AlignmentPreviewButton* reset_coordinates_button_{};
};

}  // namespace vecto_desktop
