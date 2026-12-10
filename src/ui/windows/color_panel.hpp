#pragma once

#include "component_animation_controls.hpp"
#include "vecto/application/color_harmony.hpp"
#include "vecto/core/editor_types.hpp"
#include "vecto/core/appearance.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/editor_services.hpp"

#include <QtCore/QPointer>
#include <QtWidgets/QWidget>

#include <functional>
#include <memory>
#include <optional>
#include <vector>

class QCheckBox;
class QComboBox;
class QLabel;
class QPushButton;
class QStackedWidget;
class QTabBar;
class QToolButton;
class QVBoxLayout;

namespace vecto::ui { class ScrubbableDoubleSpinBox; }

namespace vecto::ui::windows {

class AppearanceColorEditSession;
struct AppearanceGradientDisplay;
class ColorFieldPicker;
class ColorPreview;
class CompactAppearanceColorControl;
class GradientRampControl;
class SwatchChipGrid;
class SwatchesPanel;

// CPANEL-001 Color dock: composes the selection's Fill/Stroke colors (Swatches
// stores color). Tabs keep one view at a time: Picker, Gradient, Recolor, Print.
// All edits use the shared appearance color session or gradient commands, so
// multi-editing, Auto Key and undo match the shared picker.
class ColorPanel final : public QWidget {
 public:
  struct Callbacks final {
    // Fill (false) or Stroke (true) targets of the current selection.
    std::function<std::vector<core::AppearanceEntrySelection>(bool stroke)> targets;
    std::function<bool()> stroke_active;
    std::function<void(bool)> set_stroke_active;
    std::function<void()> preview;  // Preview-only scene submission.
    std::function<void()> changed;  // Committed document change.
    std::function<void(QString)> failed;
    // Painting tools (Paint Brush, Fill, Blob Brush): the picker, Before/After and
    // harmonies follow the brush color instead of the selection's Fill/Stroke.
    std::function<bool()> ink_active;
    std::function<core::Color()> ink_color;
    std::function<void(core::Color)> set_ink;
  };
  enum class Page { picker, gradient, recolor, print };
  ColorPanel(core::EditorServices& editor, SwatchesPanel& swatches, Callbacks callbacks, QWidget* parent = nullptr);
  ~ColorPanel() override;

  // Value refresh only; never rebuilds widgets.
  void refresh();

  // Automation seams.
  [[nodiscard]] ColorFieldPicker& picker() const noexcept { return *picker_; }
  [[nodiscard]] std::vector<core::Color> harmonyColors() const { return harmony_colors_; }
  void setHarmonyRule(application::HarmonyRule rule);
  void showPage(Page page);
  // Swatches › Open in Color Panel: the color becomes a reference for the picker,
  // readout and harmonies without editing anything (dragging the picker explores
  // from it). It ends when the Fill/Stroke targets change.
  void showReference(core::Color color, QString label);
  [[nodiscard]] std::optional<core::Color> referenceColor() const {
    return reference_ ? std::optional{reference_->color} : std::nullopt;
  }

 protected:
  void showEvent(QShowEvent* event) override;
  void hideEvent(QHideEvent* event) override;
  bool eventFilter(QObject* watched, QEvent* event) override;

 private:
  struct TargetState final {
    std::optional<core::Color> color;  // First target's displayed color.
    bool mixed{}, exists{}, enabled{};
  };
  [[nodiscard]] bool strokeActive() const;
  [[nodiscard]] bool inkActive() const;
  void refreshInk();
  [[nodiscard]] TargetState targetState(bool stroke) const;
  // The gradient shown on the Fill or Stroke swatch (the first target's entry).
  [[nodiscard]] AppearanceGradientDisplay gradientDisplay(bool stroke) const;
  [[nodiscard]] core::ColorProfile gamut() const;
  // Selected gradient key in gradient mode, else the targets' single color.
  [[nodiscard]] std::optional<core::Color> activeColor() const;
  void setStrokeActive(bool stroke);
  void setWheelKind(application::ColorWheelKind kind);
  void refreshPicker();
  void refreshRecent();
  void applyColor(core::Color color);
  void swapFillStroke();
  void report(const core::ActionResult& result);
  void loadOptions();
  void storeOptions() const;
  // CPANEL-002 harmonies (color_panel_harmony.cpp).
  QWidget* buildHarmony();
  void refreshHarmony(std::optional<core::Color> preview = std::nullopt);
  void harmonyDragged(int index, double hue);
  void addHarmonyToSwatches();
  // CPANEL-003 print checks (color_panel_production.cpp); shown with a CMYK profile.
  QWidget* buildProduction();
  void refreshProduction();
  void snapToPrintable();
  void snapGradientToPrintable();
  [[nodiscard]] bool hasPressProfile() const;
  [[nodiscard]] std::vector<char> printable(const std::vector<core::Color>& colors) const;
  // CPANEL-004 gradient mode (color_panel_gradient.cpp): the picker edits the
  // selected key of the active target's ramp.
  struct GradientTarget final {
    std::vector<core::AppearanceEntrySelection> entries;  // Targets with a ramp.
    bool path{};  // Stroke along-path gradient.
    std::vector<core::GradientStop> stops;  // Primary target's displayed stops.
    core::BlendColorSpace interpolation{core::BlendColorSpace::oklch};
    bool longest_hue_route{};
  };
  [[nodiscard]] std::optional<GradientTarget> gradientTarget() const;
  [[nodiscard]] std::vector<core::PathGradientStopSelection> stopSelections(
      const GradientTarget& target, const core::Uuid& stop) const;
  [[nodiscard]] std::vector<core::AnimationPropertyAddress> gradientAddresses(std::string_view field) const;
  // The selected key's channel `field` on every corresponding target stop.
  [[nodiscard]] std::vector<core::AnimationPropertyAddress> gradientStopAddresses(std::string_view field) const;
  void editGradientStopShape(std::string_view field, core::AnimationValue value);
  [[nodiscard]] std::optional<core::Color> selectedStopColor(const GradientTarget& target) const;
  QWidget* buildGradient();
  void refreshGradient();
  void gradientFromHarmony();
  void sortGradient(core::ColorAnimationComponent component);
  [[nodiscard]] std::vector<core::AnimationPropertyAddress> gradientColorAddresses() const;
  void previewGradientColorEdit(core::ColorAnimationComponent component, double value);
  void finishGradientColorEdit(bool apply);
  bool beginPickerEdit();
  void previewPickerEdit(core::Color color);
  void commitPickerEdit();
  void cancelPickerEdit();
  void editStops(const char* label, const std::function<std::vector<core::GradientStop>(
      std::vector<core::GradientStop>)>& edit);
  // CPANEL-005 recolor (color_panel_recolor.cpp), the Recolor page.
  struct RecolorEntry final {
    core::AppearanceEntrySelection selection;
    bool gradient{}, path{};
    core::Color color;                      // Solid entries.
    std::vector<core::GradientStop> stops;  // Gradient entries.
  };
  void buildRecolor(QVBoxLayout& layout);
  void startRecolor();
  void previewRecolor();
  void finishRecolor(bool apply);
  void refreshRecolor();
  [[nodiscard]] std::vector<RecolorEntry> recolorEntries() const;

  core::EditorServices& editor_;
  SwatchesPanel& swatches_;
  Callbacks callbacks_;
  std::unique_ptr<AppearanceColorEditSession> fill_session_, stroke_session_;
  CompactAppearanceColorControl *fill_{}, *stroke_{};
  QToolButton* swap_{};
  ColorPreview *before_{}, *after_{};
  QLabel* readout_{};
  QTabBar* tabs_{};
  QStackedWidget* pages_{};
  QWidget* harmony_block_{};  // Visible beside the Picker, Gradient and Recolor pages.
  QComboBox* wheel_kind_combo_{};
  ColorFieldPicker* picker_{};
  SwatchChipGrid* recent_{};
  std::optional<core::Color> before_color_;
  std::vector<core::AppearanceEntrySelection> before_targets_;
  application::ColorWheelKind wheel_kind_{application::ColorWheelKind::oklch};
  // Harmony state is transient panel state, never document intent.
  application::HarmonyRule rule_{application::HarmonyRule::complementary};
  application::HarmonyStyle harmony_style_{application::HarmonyStyle::vibrant};
  double spread_{30};
  std::vector<application::HarmonyMember> custom_;
  std::vector<core::Color> harmony_colors_;
  QComboBox* rule_combo_{};
  ui::ScrubbableDoubleSpinBox* spread_field_{};
  SwatchChipGrid* harmony_grid_{};
  // Print page.
  QWidget *print_checks_{}, *print_missing_{}, *print_ink_actions_{};
  QCheckBox *print_overlay_{}, *print_all_keys_{};
  SwatchChipGrid* print_keys_{};
  QLabel *print_status_{}, *ink_status_{};
  QPushButton* printable_{};
  // Gradient page.
  QWidget *gradient_section_{}, *gradient_missing_{};
  GradientRampControl* gradient_ramp_{};
  QComboBox* gradient_interpolation_{};
  QToolButton* gradient_longest_hue_route_{};
  QLabel* gradient_status_{};
  QPushButton* gradient_from_harmony_{};
  ui::ScrubbableDoubleSpinBox *gradient_hue_{}, *gradient_saturation_{}, *gradient_stop_midpoint_{};
  QComboBox* gradient_stop_interpolation_{};
  // Relative gestures edit existing per-stop color channels.
  struct GradientColorStart final { core::AnimationPropertyAddress color; double value{}; };
  std::vector<GradientColorStart> gradient_color_starts_;
  std::optional<GradientTarget> gradient_color_edit_;
  std::optional<core::Document> gradient_color_source_;
  core::ColorAnimationComponent gradient_color_component_{core::ColorAnimationComponent::hue};
  std::int32_t gradient_color_frame_{};
  std::uint64_t gradient_color_session_{};
  core::Uuid gradient_stop_;
  std::optional<GradientTarget> stop_edit_;  // Active picker edit of a key.
  AuthoredControlBindings gradient_bindings_;
  // Recolor preview (a cancellable transaction).
  bool recolor_active_{};
  std::vector<RecolorEntry> recolor_entries_;  // Captured before the preview.
  std::vector<core::Color> recolor_sources_;   // Unique source colors.
  std::vector<core::Uuid> recolor_selection_;
  std::optional<core::Color> recolor_base_;
  std::vector<core::Color> recolor_harmony_;   // Harmony the preview was built from.
  SwatchChipGrid *recolor_from_{}, *recolor_to_{};
  QPushButton *recolor_start_{}, *recolor_apply_{}, *recolor_cancel_{};
  QCheckBox* recolor_linked_{};
  QLabel* recolor_status_{};
  bool refreshing_{};
  struct Reference final {
    core::Color start, color;
    QString label;
    std::vector<core::AppearanceEntrySelection> targets;  // Targets when it was opened.
  };
  std::optional<Reference> reference_;
  bool ink_shown_{};                     // The last refresh showed the brush color.
  std::optional<core::Color> ink_edit_;  // Brush color when the picker drag began.
  [[nodiscard]] std::vector<core::AppearanceEntrySelection> currentTargets() const;
};

}  // namespace vecto::ui::windows
