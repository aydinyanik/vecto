#pragma once
#include "vecto/core/lens_flare_presets.hpp"

#include <QtCore/QPointer>
#include <QtWidgets/QFrame>

#include <functional>
#include <string>
#include <vector>

class QCheckBox;
class QLineEdit;
class QPushButton;
class QScrollArea;
class QTabBar;
class QToolButton;

namespace vecto::ui::windows {
class SwatchChipGrid;

// The Lens Flare preset gallery (LF-3), opened from the inspector's Look chip: search,
// category tabs (All, Favorites, the preset categories, My Presets), a grid of
// thumbnail tiles (name, tags, favourite star) on the shared chip grid, and Apply /
// Add Its Elements with "Keep my Light Source, animation and occluders". Hovering a
// tile (or moving the keyboard selection) previews it on the selected FX through the
// shared FX compare preview; leaving, Escape and closing restore the FX. A floating
// popup sized to the screen, independent of the inspector width.
class LensFlarePresetGallery final : public QFrame {
 public:
  struct Callbacks final {
    std::function<void(const core::LensFlarePreset&, core::LensFlarePresetMode)> preview;
    std::function<void()> restore;
    std::function<void(const core::LensFlarePreset&, core::LensFlarePresetMode)> apply;
    // Save as Preset… for the current FX (the dialog runs after the popup closes); the
    // new preset's ID, or empty when cancelled.
    std::function<std::string()> save;
    std::function<void(QString)> failed;
  };
  LensFlarePresetGallery(Callbacks callbacks, QWidget* parent);
  // Opens under `anchor` with `current` (the preset the FX shows) selected.
  void open(QWidget& anchor, const std::string& current);
  // Automation and tests: the preset IDs of the visible tiles, in order.
  [[nodiscard]] const std::vector<std::string>& shown() const noexcept { return shown_; }

 protected:
  void keyPressEvent(QKeyEvent* event) override;
  void hideEvent(QHideEvent* event) override;
  bool eventFilter(QObject* watched, QEvent* event) override;

 private:
  void rebuild();
  void select(int index, bool preview);
  void hover(int index);
  void apply(core::LensFlarePresetMode mode);
  void context(int index, QPoint global);
  // Runs a dialog with the popup closed, then reopens it.
  void with_dialog(const std::function<void()>& dialog);
  [[nodiscard]] core::LensFlarePresetMode apply_mode() const;
  [[nodiscard]] const core::LensFlarePreset* preset(int index) const;
  void ensure_visible(int index);

  Callbacks callbacks_;
  QLineEdit* search_{};
  QTabBar* categories_{};
  QScrollArea* scroll_{};
  SwatchChipGrid* grid_{};
  QCheckBox* keep_{};
  QPushButton* add_{};
  QPushButton* apply_{};
  QToolButton* import_{};
  QToolButton* save_{};
  std::vector<std::string> shown_;
  std::string current_;
  bool previewing_{}, reopening_{};
  QPointer<QWidget> anchor_;
};
} // namespace vecto::ui::windows
