#pragma once
// The floating canvas bar for Artistic Text on a curve: direction, normal offset
// and glyph deformation of the selected Artistic Text.
#include "desktop_shell.hpp"

#include <QtWidgets/QFrame>

namespace vecto::ui { class ScrubbableDoubleSpinBox; }
namespace vecto::ui::windows { class MixedStateCheckBox; }

namespace vecto_desktop {

class ArtisticTextBar final : public QFrame {
 public:
  ArtisticTextBar(DesktopShell& shell, QWidget* parent);

  // Shown while the Artistic Text tool is active or Artistic Text is selected.
  void refresh(bool tool_active);

  [[nodiscard]] vecto::ui::ScrubbableDoubleSpinBox* offset() const noexcept { return artistic_text_offset_; }
  [[nodiscard]] vecto::ui::windows::MixedStateCheckBox* flip() const noexcept { return artistic_text_flip_; }
  [[nodiscard]] vecto::ui::windows::MixedStateCheckBox* deform() const noexcept { return artistic_text_deform_; }

 private:
  void sync_panels();
  void command_failed(const QString& error);

  DesktopShell& shell_;
  vecto::core::EditorServices& editor_;
  vecto::ui::windows::ProductCanvas* canvas_;
  vecto::ui::windows::MixedStateCheckBox *artistic_text_flip_{}, *artistic_text_deform_{};
  vecto::ui::ScrubbableDoubleSpinBox* artistic_text_offset_{};
};

}  // namespace vecto_desktop
