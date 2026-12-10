#pragma once
// The Pixel Select tool's context toolbar: selection shape, combination, tolerance,
// feathering, selection commands and the pixel transform.
#include "desktop_shell.hpp"

#include <QtWidgets/QScrollArea>

#include <functional>

namespace vecto_desktop {

class PixelSelectionBar final : public QScrollArea {
 public:
  // `refresh_context` runs after the bar changed the canvas selection options.
  PixelSelectionBar(DesktopShell& shell, std::function<void()> refresh_context, QWidget* parent);

  // Shows the canvas selection options and whether a pixel transform is active.
  void refresh_values() { refresh_values_(); }

 private:
  vecto::core::EditorServices& editor_;
  vecto::ui::windows::ProductCanvas* canvas_;
  std::function<void()> refresh_context_;
  std::function<void()> refresh_values_;
};

}  // namespace vecto_desktop
