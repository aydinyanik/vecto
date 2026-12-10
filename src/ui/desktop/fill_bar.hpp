#pragma once
// The Fill tool's context toolbar (docs/features/fill.md): what bounds the fill,
// tolerance, gap closing, expansion under lines and opacity.
#include "desktop_shell.hpp"

#include <QtWidgets/QScrollArea>

#include <functional>

namespace vecto_desktop {

class FillBar final : public QScrollArea {
 public:
  // `refresh_context` runs after the bar changed the canvas fill options.
  FillBar(DesktopShell& shell, std::function<void()> refresh_context, QWidget* parent);
  // Shows the canvas fill options and whether a Drawing Layer can gain Color layers.
  void refresh_values() { refresh_values_(); }

 private:
  vecto::core::EditorServices& editor_;
  vecto::ui::windows::ProductCanvas* canvas_;
  std::function<void()> refresh_context_;
  std::function<void()> refresh_values_;
};

}  // namespace vecto_desktop
