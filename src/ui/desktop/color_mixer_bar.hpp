#pragma once
// The Paint Brush tool's Color Mixer in the context toolbar's upper row
// (docs/features/color-mixer.md): the mixing strip with half-height buttons at
// its sides and the mixer menu. The mixer is per-user tool state saved in the
// user settings directory, never document state.
#include "desktop_shell.hpp"

#include "vecto/application/color_mixer.hpp"

#include <QtCore/QTimer>
#include <QtWidgets/QFrame>

#include <filesystem>
#include <future>
#include <memory>
#include <optional>

class QAction;
class QMenu;
class QToolButton;

namespace vecto_desktop {

class ColorMixerPresetThumbnails;
class ColorMixerRelightBar;
class ColorMixerStrip;

class ColorMixerBar final : public QFrame {
 public:
  ColorMixerBar(DesktopShell& shell, QWidget* parent);
  ~ColorMixerBar() override;

  // Shown only while the Paint Brush tool is active.
  void set_active(bool active);
  // Places the bar in the upper row at `x`; the Relight bar floats on the canvas.
  void place(int x);
  [[nodiscard]] vecto::application::ColorMixer& mixer() noexcept { return mixer_; }
  // Undo/Redo with the pointer over the mixer belong to the mixer's own
  // history, never to the document.
  [[nodiscard]] bool claims_history(bool redo);

 private:
  void ensure_loaded();
  void changed();
  void sync_buttons();
  void save_current();
  void pick(vecto::core::Color color, const vecto::core::Uuid& swatch, bool final);
  void remix();
  void adopt(const vecto::application::ColorMixer& other);
  void populate_menu(QMenu& menu);
  void show_cell_menu(QPoint global, std::optional<std::pair<int, int>> cell);
  void make_swatch(int column, int row);
  void mix_from_canvas();
  void cel_shading(std::vector<vecto::core::Color> bases);
  void start_relight();
  void finish_relight(bool keep);
  void save_mixer_as(const vecto::application::ColorMixer& mixer);
  void rename_mixer();
  void delete_mixer();
  [[nodiscard]] QToolButton* make_button(QStringView icon, const QString& tooltip, const QString& name);

  DesktopShell& shell_;
  vecto::core::EditorServices& editor_;
  vecto::application::ColorMixer mixer_;
  ColorMixerStrip* strip_{};
  QToolButton *menu_button_{}, *add_button_{}, *wet_button_{}, *grid_button_{}, *value_button_{}, *remix_button_{},
      *clear_button_{}, *undo_button_{}, *redo_button_{};
  std::unique_ptr<ColorMixerPresetThumbnails> thumbnails_;
  ColorMixerRelightBar* relight_{};
  std::optional<vecto::application::ColorMixer> relight_base_;
  QTimer save_timer_;
  std::future<void> warm_;
  bool loaded_{};
};

// User settings directory for mixers (VECTO_COLOR_MIXER_PATH overrides).
[[nodiscard]] std::filesystem::path color_mixer_directory();

}  // namespace vecto_desktop
