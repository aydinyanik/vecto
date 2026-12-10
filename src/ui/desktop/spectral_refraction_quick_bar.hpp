#pragma once

#include <QtWidgets/QScrollArea>
#include <cstdint>
#include <functional>
#include <vector>

namespace vecto::core { struct EditorServices; struct EffectSelection; enum class EffectType : std::uint8_t; }
namespace vecto::ui::windows { class SpectralRefractionControls; }
namespace vecto_desktop {
class SpectralRefractionQuickBar final : public QScrollArea {
 public:
  using SelectionProvider = std::function<std::vector<vecto::core::EffectSelection>(vecto::core::EffectType)>;
  SpectralRefractionQuickBar(vecto::core::EditorServices&, std::function<void()> changed,
      std::function<void()> previewed, std::function<void(QString)> failed, QWidget* parent,
      SelectionProvider selected = {});
  void sync();
  QSize sizeHint() const override;
 private:
  vecto::core::EditorServices& editor_;
  vecto::ui::windows::SpectralRefractionControls* controls_{};
};
}
