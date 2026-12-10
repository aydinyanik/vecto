#pragma once

#include "ui_theme_palette.hpp"
#include <QtWidgets/QWidget>
#include <functional>

namespace vecto::ui::windows {
class ThemeWorkspacePreview;

class ThemePreview final : public QWidget {
 public:
  explicit ThemePreview(QWidget* parent = nullptr);
  void setTheme(UiTheme theme, const UiThemePalette& palette);
  void setRole(ThemeColorRole role);
  std::function<void(ThemeColorRole)> roleSelected;

 protected:
  bool eventFilter(QObject* watched, QEvent* event) override;

 private:
  void sample(QWidget& widget, ThemeColorRole role);
  ThemeWorkspacePreview* workspace_{};
};
}  // namespace vecto::ui::windows
