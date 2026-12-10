#pragma once
// The dockable tool rail: the canvas tools, the Shapes, Text and Blob Brush/Knife flyouts, and the
// mini swatch palette below the last tool.
#include "desktop_shell.hpp"

#include <QtWidgets/QFrame>

#include <array>
#include <functional>

class QAction;
class QMenu;
class QPushButton;
namespace vecto::ui::windows {
class BlobKnifeToolFlyout;
class FlyoutToolButton;
class PrimitiveCatalogPopup;
class RailSwatchPalette;
class TextToolFlyout;
class ToolRailLayout;
}

namespace vecto_desktop {

class ToolRail final : public QFrame {
 public:
  // The Shapes flyout offers the creation actions; the Text flyout opens the Font Manager.
  ToolRail(DesktopShell& shell, QAction* create_rectangle_action, QAction* create_background_action,
           const std::array<QAction*, 29>& primitive_actions,
           std::function<void()> show_font_manager, QWidget* parent);

  // Checks the button of the canvas's active tool.
  void sync_tools();
  // Shows the active Pixel Select mode (a vecto::core::PixelSelectionShape value) on the rail button.
  void sync_pixel_select_mode(int mode);
  // Horizontal rails wrap their tools into rows at the available width.
  void set_orientation(Qt::Orientation orientation);
  void layout_tools();
  void set_covered_bottom(int pixels);
  // The Node Graph panel's expand toggle at the rail's foot, shown outside
  // Animation Mode while that panel is collapsed.
  void sync_bottom_panel_toggle(bool shown);
  [[nodiscard]] QPushButton* bottom_panel_toggle() const noexcept { return bottom_panel_toggle_; }
  [[nodiscard]] QSize content_size() const;
  // The mini swatch palette sits below the last visible tool.
  void set_swatches(vecto::ui::windows::RailSwatchPalette* swatches) noexcept { rail_swatches_ = swatches; }
  [[nodiscard]] vecto::ui::windows::RailSwatchPalette* swatches() const noexcept { return rail_swatches_; }

  [[nodiscard]] QPushButton* move_tool() const noexcept { return move_tool_; }
  [[nodiscard]] QPushButton* node_tool() const noexcept { return node_tool_; }
  [[nodiscard]] QPushButton* corner_tool() const noexcept { return corner_tool_; }
  [[nodiscard]] QPushButton* pen_tool() const noexcept { return pen_tool_; }
  [[nodiscard]] QPushButton* pencil_tool() const noexcept { return pencil_tool_; }
  [[nodiscard]] QPushButton* paint_brush_tool() const noexcept { return paint_brush_tool_; }
  [[nodiscard]] QPushButton* pixel_select_tool() const noexcept { return pixel_select_tool_; }
  [[nodiscard]] QPushButton* fill_tool() const noexcept { return fill_tool_; }
  [[nodiscard]] vecto::ui::windows::BlobKnifeToolFlyout* blob_knife_tool() const noexcept { return blob_knife_tool_; }
  [[nodiscard]] QAction* blob_brush_tool() const noexcept;
  [[nodiscard]] QAction* knife_tool() const noexcept;
  [[nodiscard]] QPushButton* stroke_width_tool() const noexcept { return stroke_width_tool_; }
  [[nodiscard]] QPushButton* gradient_tool() const noexcept { return gradient_tool_; }
  [[nodiscard]] QPushButton* shape_builder_tool() const noexcept { return shape_builder_tool_; }
  [[nodiscard]] QPushButton* blend_tool() const noexcept { return blend_tool_; }
  [[nodiscard]] QPushButton* point_cloud_tool() const noexcept { return point_cloud_tool_; }
  [[nodiscard]] vecto::ui::windows::FlyoutToolButton* shape_tool() const noexcept { return shape_tool_; }
  [[nodiscard]] vecto::ui::windows::TextToolFlyout* text_tool() const noexcept { return text_tool_; }
  [[nodiscard]] QMenu* shape_menu() const noexcept { return shape_menu_; }
  [[nodiscard]] vecto::ui::windows::PrimitiveCatalogPopup* primitive_catalog() const noexcept { return primitive_catalog_; }

 private:
  [[nodiscard]] vecto::ui::windows::ProductCanvas& canvas() const { return shell_.canvas(); }
  void sync_panels();
  void command_failed(const QString& error);
  void show_status(const QString& message);

  DesktopShell& shell_;
  vecto::core::EditorServices& editor_;
  QAction* create_rectangle_action_;
  // Creates on click: a Background has no size to draw, so it never arms the shape tool.
  QAction* create_background_action_;
  std::array<QAction*, 29> primitive_actions_;
  std::function<void()> show_font_manager_;
  vecto::ui::windows::ToolRailLayout* rail_layout_;
  QPushButton *move_tool_{}, *node_tool_{}, *corner_tool_{}, *pen_tool_{}, *pencil_tool_{},
      *paint_brush_tool_{}, *pixel_select_tool_{}, *fill_tool_{}, *stroke_width_tool_{},
      *gradient_tool_{}, *shape_builder_tool_{}, *blend_tool_{}, *point_cloud_tool_{};
  vecto::ui::windows::FlyoutToolButton* shape_tool_{};
  vecto::ui::windows::TextToolFlyout* text_tool_{};
  vecto::ui::windows::BlobKnifeToolFlyout* blob_knife_tool_{};
  QMenu* shape_menu_{};
  vecto::ui::windows::FlyoutToolButton* isolation_tool_{};
  QPushButton* bottom_panel_toggle_{};
  int pixel_select_mode_{-1};
  std::array<QAction*, 2> isolation_actions_{};
  vecto::ui::windows::PrimitiveCatalogPopup* primitive_catalog_{};
  vecto::ui::windows::RailSwatchPalette* rail_swatches_{};
};

}  // namespace vecto_desktop
