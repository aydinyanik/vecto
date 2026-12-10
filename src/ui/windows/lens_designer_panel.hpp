#pragma once
#include "lens_designer_preview.hpp"
#include "vecto/core/appearance.hpp"
#include "vecto/core/lens_flare.hpp"
#include <QtCore/QPointer>
#include <QtCore/QThreadPool>
#include <QtCore/QTimer>
#include <QtGui/QImage>
#include <QtWidgets/QDialog>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <vector>

class QBoxLayout;
class QComboBox;
class QLabel;
class QScrollArea;
class QToolButton;

namespace vecto::core {
struct EditorServices;
}

namespace vecto::ui::windows {
class DrawingThumbnails;
class LensDesignerPreview;
class LensFlareEffectControls;
class SwatchChipGrid;

// The Lens Designer (LF-2b): a non-modal window for one Lens Flare FX with the shared
// custom title bar (title, minimize/maximize/close, header drag and edge resize, as
// Render Settings), opened by Edit Lens… or double-clicking an element. Left: the element library (every kind,
// production-shader thumbnails; double-click or drag into the stack) and the built-in
// optical textures (LF-5; each adds a Textured element of that texture). Centre: a live
// preview through the production layout and flare shader over Current Frame, Black
// or Checker, with a draggable preview light that never changes the document, the
// Show Triggers overlays and Solo Selected. Right: the element stack with groups and
// the selected element's or group's attributes — the inspector's own controls and
// commands (LensFlareEffectControls in Designer mode), so every edit is one undo step.
class LensDesignerPanel final : public QDialog {
 public:
  enum class Background { current_frame, black, checker };
  LensDesignerPanel(core::EditorServices&, std::function<void()> changed, std::function<void(QString)> failed,
                    QWidget* parent = nullptr);
  ~LensDesignerPanel() override;
  // Shows `effect` (a Lens Flare FX) and keeps it until another one is opened.
  void open(const core::EffectSelection& effect);
  // The document, frame or selection changed.
  void refresh();
  [[nodiscard]] std::optional<core::EffectSelection> effect() const { return effect_; }
  [[nodiscard]] LensFlareEffectControls* controls() const { return controls_; }
  [[nodiscard]] SwatchChipGrid* library() const { return library_; }
  // The built-in optical textures (LF-5): a click adds a Textured element of that texture.
  [[nodiscard]] SwatchChipGrid* textures() const { return textures_; }
  [[nodiscard]] LensDesignerPreview* preview() const { return preview_; }
  // The preview light when moved away from the document's light (a view state).
  [[nodiscard]] std::optional<core::Point> previewLight() const { return preview_light_; }
  void setPreviewLight(std::optional<core::Point> light);
  void setBackground(Background);
  // Renders the preview now and waits for it (tests). Interactive changes render
  // off the UI thread, latest request wins (schedule).
  void renderNow();

 protected:
  void resizeEvent(QResizeEvent*) override;

 private:
  [[nodiscard]] const core::EffectEntry* entry() const;
  void build_library();
  void build_texture_library();
  void schedule();
  // One preview frame's inputs, taken on the UI thread.
  struct PreviewRequest final {
    core::LensFlareSettings settings;
    core::Rect frame{};
    core::Point light{};
    double seconds{};
    std::vector<std::uint8_t> plate;
    QSize size;
    std::uint64_t generation{};
  };
  [[nodiscard]] std::optional<PreviewRequest> preview_request();
  void render_preview();
  void start_render(PreviewRequest request);
  void rendered(std::uint64_t generation, QImage image);
  void arrange();
  [[nodiscard]] QImage background_image(QSize size) const;

  core::EditorServices& editor_;
  std::function<void()> changed_;
  std::function<void(QString)> failed_;
  std::optional<core::EffectSelection> effect_;
  std::optional<core::Point> preview_light_;
  Background background_{Background::current_frame};
  bool triggers_{};
  QBoxLayout* columns_{};
  QWidget* left_{};
  QWidget* centre_{};
  QWidget* right_{};
  // A wide designer's own scrolling library and stack columns (narrow: unused).
  QScrollArea* left_scroll_{};
  QScrollArea* right_scroll_{};
  std::optional<bool> narrow_;
  QLabel* empty_{};
  SwatchChipGrid* library_{};
  SwatchChipGrid* textures_{};
  LensDesignerPreview* preview_{};
  LensFlareEffectControls* controls_{};
  QComboBox* background_combo_{};
  QToolButton* triggers_button_{};
  QToolButton* solo_button_{};
  QScrollArea* scroll_{};
  DrawingThumbnails* frames_{};
  QTimer render_timer_;
  // The preview's GPU frames render on this one worker; while one is in flight only
  // the newest request waits (latest wins), so drags never queue stale frames.
  QThreadPool render_pool_;
  bool rendering_{};
  std::optional<PreviewRequest> pending_;
  std::uint64_t generation_{}, shown_{};
  LensDesignerPreview::View view_now_{};
};

// Before the Lens Designer first shows: centres it over the visible part of `window`
// at a comfortable size that fits the screen's available area. A placement the
// person chose this session is kept; a designer whose screen is gone comes back
// over the window. Wayland compositors place new windows themselves: there the
// size applies and the position is the compositor's.
void place_lens_designer(QWidget& designer, const QWidget& window);

// Edit Lens…: opens the Lens Designer on an FX. The application window installs the
// opener (it owns the designer window); false when none is installed.
void set_lens_designer_opener(std::function<void(const core::EffectSelection&)> opener);
bool open_lens_designer(const core::EffectSelection& effect);
} // namespace vecto::ui::windows
