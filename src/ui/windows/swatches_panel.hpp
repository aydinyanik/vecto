#pragma once

#include "swatch_chip_grid.hpp"
#include "swatch_color_words.hpp"
#include "vecto/application/color_exposure.hpp"
#include "vecto/core/editor_types.hpp"

#include <QtCore/QPointer>
#include <QtCore/QTimer>
#include <QtWidgets/QWidget>

#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <thread>
#include <vector>

class QComboBox;
class QImage;
class QLineEdit;
class QMenu;
class QScrollArea;
class QToolButton;
class QVBoxLayout;

namespace vecto::core {
struct SwatchTransfer;
}  // namespace vecto::core

namespace vecto::ui::windows {

class ColorPickerPopover;
class GradientSwatchEditor;
class ColorPickerAnimationBindings;

// SWATCH-001 Swatches dock. The document's colors (Recent, swatch groups and
// Document Colors) stay pinned on top; every library and preset scrolls below,
// and the selector between them jumps to one. The document owns swatches and
// links; view options are per-user settings.
class SwatchesPanel final : public QWidget {
 public:
  struct Callbacks final {
    // Fill (false) or Stroke (true) targets of the current selection.
    std::function<std::vector<core::AppearanceEntrySelection>(bool stroke)> targets;
    // Whether Stroke is the last active Fill/Stroke target.
    std::function<bool()> stroke_active;
    std::function<void()> preview;  // Preview-only scene submission.
    std::function<void()> changed;  // Committed document change.
    std::function<void(QString)> failed;
    // SWATCH-003: current document file name for collision naming ("Logo.vecto").
    std::function<QString()> document_label;
    // Whether a tool that paints with its own color (Paint Brush, Fill, Blob Brush)
    // is active: a click then only sets that color instead of applying to the selection.
    std::function<bool()> ink_active;
    // Sets the brush color of those tools; `swatch` is the Global/Spot document
    // swatch the Paint Brush ink stays linked to (empty: a copied color).
    std::function<void(core::Color, const core::Uuid& swatch)> set_ink;
    // Paint Brush active: Shift+click adds a color to its Color Set or removes it
    // (docs/features/color-sets.md).
    std::function<bool()> color_sets_active;
    // Right-click › Open in Color Panel: show the color there as a reference.
    std::function<void(core::Color, QString label)> open_in_color_panel;
  };
  SwatchesPanel(core::EditorServices& editor, Callbacks callbacks, QWidget* parent = nullptr);
  ~SwatchesPanel() override;
  // Cheap: coalesces into one bounded rebuild while visible.
  void refresh();
  // Applies a chip-equivalent swatch to the active targets (click semantics).
  core::ActionResult applySwatch(const core::Uuid& swatch, bool other_target,
                                 core::SwatchApplyMode mode = core::SwatchApplyMode::automatic);
  // Opens the shared picker on the given swatches (panel multi-selection); a
  // gradient swatch opens the gradient swatch editor.
  void editSwatches(std::vector<core::Uuid> swatches, QWidget* anchor = nullptr);
  void editGradientSwatch(const core::Uuid& swatch, QWidget* anchor = nullptr);
  // New Gradient Swatch: the primary Fill's (or Stroke's) gradient, else a default ramp.
  core::ActionResult newGradientSwatch();
  // Rail mini palette: Recent colors, and Global/Spot document swatches that
  // are currently linked by a visible use, in panel order as one flat list.
  [[nodiscard]] std::vector<SwatchChip> recentPaletteChips() const;
  [[nodiscard]] std::vector<SwatchChip> paletteChips() const;
  // Click semantics shared with the rail flyout (Alt applies to the other target).
  core::ActionResult applyPaletteChip(const SwatchChip& chip, bool other_target);
  // Hover preview shared with the rail flyout (null restores the targets).
  void previewPaletteChip(const SwatchChip* chip);
  [[nodiscard]] const std::vector<core::Uuid>& selectedSwatches() const noexcept { return selected_; }
  [[nodiscard]] bool previewActive() const noexcept { return hovered_.has_value(); }

 protected:
  void showEvent(QShowEvent* event) override;
  void hideEvent(QHideEvent* event) override;
  bool eventFilter(QObject* watched, QEvent* event) override;
  // Dropped color chips and Fill/Stroke settings create a Global swatch.
  void dragEnterEvent(QDragEnterEvent* event) override;
  void dragMoveEvent(QDragMoveEvent* event) override;
  void dropEvent(QDropEvent* event) override;
  void resizeEvent(QResizeEvent* event) override;

 private:
  struct ViewOptions final {
    bool list{}, large{}, show_recent{true}, show_document{true};
    // Library and preset filter beside the selector; at least one stays on.
    bool library_solid{true}, library_gradient{true};
    core::SwatchSort sort{core::SwatchSort::manual};
  };
  struct Section final {
    enum class Kind { recent, group, document, library };
    Kind kind{Kind::group};
    core::Uuid group;
    QString title;
    std::vector<SwatchChip> chips;
    QString library{};  // Library file (Kind::library); chip ids are library swatch ids.
    // The merged Swatches grid: each chip's swatch group, parallel to `chips`.
    std::vector<core::Uuid> chip_groups;
    friend bool operator==(const Section&, const Section&) = default;
  };
  void loadOptions();
  void storeOptions() const;
  void buildMenu(QMenu& menu);
  void rebuild();
  // Rebuilds when the panel's dock tab comes forward after refreshes were skipped behind it.
  void watchDockTab();
  [[nodiscard]] std::vector<Section> collectSections() const;
  // Name, hex, or a color description ("red", "dark olive", "warm pastel") matching
  // any of the colors by value (swatch_color_words.hpp).
  [[nodiscard]] bool matchesFilter(const QString& name, core::Color color,
                                   const std::vector<core::GradientStop>& stops = {}) const;
  void populate(const std::vector<Section>& sections);
  QWidget* sectionHeader(const Section& section, QWidget* parent);
  // Pinned document area: as tall as its content, up to a share of the panel.
  void fitPinnedArea();
  void chipClicked(const Section& section, int index, Qt::KeyboardModifiers modifiers);
  void chipContext(const Section& section, int index, QPoint global, QWidget* anchor);
  // Find Similar, Open in Color Panel and (outside the library list) Show Preset,
  // shared by every chip menu.
  void appendColorActions(QMenu& menu, const SwatchChip& chip, bool library_chip);
  void setLibraryKinds(bool solid, bool gradient);
  void groupContext(const core::Uuid& group, QPoint global);
  void chipDropped(const Section& section, const core::Uuid& swatch, int index, bool replace);
  void previewChip(const SwatchChip* chip, bool from_flyout = false);
  void cancelPreview(bool notify = true);
  core::ActionResult applyChip(const SwatchChip& chip, bool other_target);
  [[nodiscard]] bool inkActive() const;
  // The clicked color becomes the brush color of the Paint Brush, Fill and Blob Brush.
  // `linkable`: a Global/Spot document swatch stays linked, so fills link to it.
  bool toggleColorSet(const SwatchChip& chip, Qt::KeyboardModifiers modifiers, bool linkable);
  core::ActionResult useAsInk(const SwatchChip& chip, bool linkable);
  core::ActionResult applyColor(core::Color color, bool other_target);
  core::ActionResult addColorSetGroup(const std::vector<core::Color>& colors);
  core::ActionResult switchTargetsToSolid(bool other_target);
  [[nodiscard]] std::vector<core::AnimationPropertyAddress> targetAddresses(bool other_target) const;
  void deleteSwatches(std::vector<core::Uuid> swatches);
  void addSelectedColors();
  void newSwatch();
  void newGroup();
  // CPANEL-006 palettes: a group of dominant image colors (swatches_panel_palette.cpp).
  void newGroupFromImage(bool selected_image);
  void extractPalette(const QImage& image, QString source);
  [[nodiscard]] bool selectionHasImage() const;
  void report(const core::ActionResult& result);
  // SWATCH-003 exchange and libraries (swatches_panel_exchange.cpp).
  void buildExchangeMenu(QMenu& menu);
  void importAse();
  void exportAse();
  void copySwatches(const std::vector<core::Uuid>& swatches);
  void pasteSwatches();
  [[nodiscard]] QString documentLabel() const;
  [[nodiscard]] const core::Document* libraryDocument(const QString& file) const;
  void appendLibrarySections(std::vector<Section>& sections) const;
  // Every user library, then every built-in preset: {library key, title}.
  [[nodiscard]] std::vector<std::pair<QString, QString>> libraryKeys() const;
  // Show Preset: the library or preset a color comes from and its swatch there.
  // A user library swatch's recorded origin, else the preset its group is named
  // after, else the first library or preset holding exactly that color.
  struct LibraryOrigin final {
    QString library;
    core::Uuid swatch;
    bool preset{};  // A built-in preset rather than a user library.
  };
  [[nodiscard]] std::optional<LibraryOrigin> libraryOrigin(const SwatchChip& chip) const;
  // Scrolls the library list to the origin and marks its chip there.
  void showLibraryOrigin(const LibraryOrigin& origin);
  void appendLibraryActions(QMenu& menu, const std::vector<core::Uuid>& swatches);
  [[nodiscard]] core::ActionResult importLibrarySwatch(const Section& section, const core::Uuid& swatch,
                                                       core::SwatchTransfer& transfer);
  [[nodiscard]] const Section* librarySectionOf(const core::Uuid& swatch) const;
  void libraryChipClicked(const Section& section, int index, Qt::KeyboardModifiers modifiers);
  void libraryChipContext(const Section& section, int index, QPoint global);
  // Library selector: jumps to a library or preset (file path or preset key) and
  // follows the scrolled position.
  void refreshLibraryCombo();
  void jumpToLibrary(const QString& library);
  void followLibraryScroll();
  void previewLibraryChip(const Section& section, int index);
  QString askName(const QString& title, const QString& initial);

  core::EditorServices& editor_;
  Callbacks callbacks_;
  ViewOptions options_;
  QLineEdit* search_{};
  std::optional<ColorQuery> color_query_;  // Parsed from the search text.
  // Library chip marked by Show Preset until a click or search moves on.
  std::optional<LibraryOrigin> marked_;
  QToolButton* menu_button_{};
  QComboBox* library_combo_{};
  QToolButton *library_solid_{}, *library_gradient_{};
  QScrollArea* pinned_scroll_{};
  QWidget* pinned_content_{};
  QVBoxLayout* pinned_layout_{};
  QScrollArea* scroll_{};
  QWidget* content_{};
  QVBoxLayout* sections_layout_{};
  std::vector<Section> shown_;
  std::vector<QPointer<SwatchChipGrid>> grids_;  // Parallel to shown_ (null when filtered out).
  std::vector<core::Uuid> selected_;
  std::optional<std::pair<int, std::string>> hovered_;  // Preview: source + id/hex key.
  QTimer rebuild_timer_;
  bool dirty_{true};
  bool dock_tab_watched_{};
  ColorPickerPopover* picker_{};
  std::unique_ptr<ColorPickerAnimationBindings> picker_keys_;
  std::vector<core::Uuid> editing_;
  application::ColorExposureSession exposure_;
  QPointer<QWidget> new_swatch_popover_;
  QPointer<GradientSwatchEditor> gradient_editor_;
  struct CachedLibrary final {
    std::filesystem::file_time_type written{};
    std::shared_ptr<const core::Document> document;
  };
  mutable std::map<QString, CachedLibrary> libraries_;
  std::uint64_t palette_generation_{};
  std::jthread palette_worker_;  // Joins before the panel's members go away.
};

// SWATCH-003 user swatch library directory (VECTO_SWATCH_LIBRARY_PATH overrides).
[[nodiscard]] std::filesystem::path swatch_library_directory();

}  // namespace vecto::ui::windows
