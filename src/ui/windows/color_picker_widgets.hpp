#pragma once
#include "async_color_sampling.hpp"
#include "color_control_value.hpp"
#include "color_component_slider.hpp"

#include "vecto/application/color_picker.hpp"
#include "vecto/core/color_exposure.hpp"
#include "vecto/core/color_component_animation.hpp"
#include <QtWidgets/QListWidget>
#include <QtWidgets/QStackedWidget>
#include "color_picker_support.hpp"
#include "eyedropper_sampling.hpp"
#include "mixed_value_widgets.hpp"
#include "swatch_link_ui.hpp"
#include "latest_pointer_frame_coalescer.hpp"
#include "ui_icons.hpp"

#include "screen_color_sampling.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <vector>
#include <QtWidgets/QComboBox>
#include <QtCore/QEvent>
#include <QtWidgets/QFrame>
#include <QtWidgets/QHBoxLayout>
#include <QtGui/QHideEvent>
#include <QtGui/QKeyEvent>
#include <QtWidgets/QLabel>
#include <QtWidgets/QLayout>
#include <QtWidgets/QLineEdit>
#include <QtGui/QMouseEvent>
#include <QtCore/QObject>
#include <QtGui/QPaintEvent>
#include <QtCore/QPointer>
#include <QtWidgets/QPushButton>
#include <QtGui/QResizeEvent>
#include <QtWidgets/QSlider>
#include <QtCore/QString>
#include <QtWidgets/QToolButton>
#include <QtWidgets/QVBoxLayout>
#include <QtWidgets/QWidget>

namespace vecto::ui::windows {

class ColorCard final : public QWidget {
 public:
  struct Callbacks final {
    std::function<bool()> begin_sampling;
    std::function<void(core::Color)> preview;
    std::function<void()> commit;
    std::function<void()> cancel;
    std::function<void()> open_picker;
  };

  explicit ColorCard(QString label, Callbacks callbacks, QWidget* parent = nullptr);
  void setDefaultValue(core::Color value);
  void editValue(core::Color value);

  void setColor(core::Color color);
  [[nodiscard]] core::Color color() const noexcept;
  void setMixedColor(bool mixed);
  // SWATCH-001 chain badge, swatch name and mixed-link state for `addresses`.
  void configureSwatchLink(core::EditorServices& editor, SwatchLinkBadge::AddressProvider addresses,
                           std::function<void()> changed, std::function<void(QString)> failed);

 protected:
  void paintEvent(QPaintEvent*) override;
  void resizeEvent(QResizeEvent* event) override;

  void mousePressEvent(QMouseEvent* event) override;
  void mouseMoveEvent(QMouseEvent* event) override;
  void mouseReleaseEvent(QMouseEvent* event) override;
  void keyPressEvent(QKeyEvent* event) override;

 private:
  void apply_sample(core::Color sampled);

  QString label_;
  Callbacks callbacks_;
  core::Color color_{76, 141, 255, 255};
  bool mixed_color_{};
  bool link_mixed_{};
  SwatchLinkBadge* link_{};
  core::EditorServices* link_editor_{};
  void refresh_swatch_link();
  SwatchEyedropperGesture<Callbacks> eyedropper_{
      *this, callbacks_, [this](core::Color sampled) { apply_sample(sampled); }};
};

class ColorPickerPopover final : public QFrame {
 public:
  struct Callbacks final {
    std::function<bool()> begin;
    std::function<void(core::Color)> preview;
    std::function<void()> commit;
    std::function<void()> cancel;
    std::function<void()> exposure_started;
    std::function<bool(double)> preview_exposure;
    // Optional RGB-only owner path for the eyedropper; regular picker edits use preview.
    std::function<void(core::Color)> preview_sample{};
    std::function<void()> sampling_started{};
    std::function<void()> sampling_cancelled{};
  };

  explicit ColorPickerPopover(Callbacks callbacks, QWidget* parent = nullptr);
  ~ColorPickerPopover() override;

  void setStableSamplingSource(bool enabled);
  void setEffectInputSampling(EffectInputProvider effects);
  void setDefaultValue(core::Color color);
  void setMixedColor(bool mixed);
  [[nodiscard]] CompactScrubbableSpinBox* exposureEditor() const;
  [[nodiscard]] std::array<CompactScrubbableSpinBox*, 9> colorEditors() const;

  struct ComponentState {
    std::array<double, 4> values{};
    std::array<bool, 4> mixed{};
    std::array<bool, 4> explicit_values{};
    std::array<bool, 4> transient_values{};
  };
  void setComponentEditing(
      std::function<std::optional<core::Color>(core::ColorAnimationComponent, double)> preview,
      std::function<std::optional<ComponentState>()> state, std::function<void()> refresh);
  [[nodiscard]] std::optional<core::ColorAnimationComponent> animationComponent(QWidget* field) const;
  void refreshAnimatedColor(core::Color color, bool reset_coordinates = false);
  [[nodiscard]] bool colorEditInProgress() const noexcept { return pending_color_.has_value(); }

  // Owner/target retirement also covers the hidden desktop-sampling phase.
  void cancelEditing();

  // SWATCH-001: link header (chain, swatch name, use count, unlink) and a
  // Swatches tab. The owning bindings supply document state and commands.
  struct SwatchHeader final {
    enum class State { none, linked, mixed, swatch };
    State state{State::none};
    QString text, tooltip;
  };
  struct SwatchChoice final { QString id, name; core::Color color; bool global{}; };
  struct SwatchHooks final {
    std::function<SwatchHeader()> header;
    std::function<std::vector<SwatchChoice>()> swatches;
    std::function<void(const QString&, bool copy)> apply;
    std::function<void()> unlink;
  };
  void setSwatchHooks(SwatchHooks hooks);
  void refreshSwatches();

  void rememberColor(core::Color color);

  void showBelow(QWidget& anchor, core::Color color, Callbacks callbacks,
                 QString accessible_role, bool explicit_actions = false);

  void showBelow(QWidget& anchor, core::Color color);

 protected:
  bool eventFilter(QObject* watched, QEvent* event) override;

  void paintEvent(QPaintEvent*) override;

  void mousePressEvent(QMouseEvent* event) override;
  void mouseMoveEvent(QMouseEvent* event) override;
  void mouseReleaseEvent(QMouseEvent* event) override;
  void hideEvent(QHideEvent* event) override;
  void keyPressEvent(QKeyEvent* event) override;

 private:
  void end_window_drag();
  void fitToContent();
  void setup_swatch_ui(QVBoxLayout& root, QHBoxLayout& modes, QHBoxLayout& body, QLayout* components);
  void show_swatch_page(bool swatches);

  void accept_explicit_edit();

  void cancel_explicit_edit();

  static constexpr const char* kVectoColorMime = "application/x-vecto-color";

  void show_clipboard_error(QWidget& anchor, QString message);

  // Numeric RGB presents the editing profile, encoded or linear. Switching only
  // changes presentation, never the authored color or its keys.
  void apply_profile_encodings();

  void apply_color(core::Color color, bool sampled = false);
  void publish_color(bool sampled = false);
  void remember_coordinates();

  void refresh_history();

  void paste_text_color(QWidget& anchor);

  void copy_application_color();

  void paste_application_color(QWidget& anchor);
  void setup_ink_row(QVBoxLayout& root);
  void refresh_ink_row();

#include "color_picker_hdr_editing.inc"
#include "color_picker_component_fields.inc"
#include "color_picker_refresh.inc"

  Callbacks callbacks_;
  std::function<std::optional<core::Color>(core::ColorAnimationComponent, double)> preview_component_;
  std::function<std::optional<ComponentState>()> component_state_;
  std::function<void()> refresh_animation_;
  QPointer<QWidget> anchor_;
  QPoint drag_start_;
  std::optional<QPoint> drag_offset_;
  bool dragging_{};
  application::ColorModel model_{application::ColorModel::hwb};
  application::ColorChannels channels_{};
  struct ModelCoordinates {
    std::optional<core::Color> source;
    std::optional<application::ColorChannels> channels;
  };
  std::array<ModelCoordinates, application::kColorModels.size()> model_coordinates_{};
  std::optional<core::Color> pending_color_;
  double rgb_hue_{};
  double oklch_hue_{};
  core::Color color_{226, 55, 188, 255};
  core::Color default_color_{226, 55, 188, 255};
  core::Color exposure_start_{};
  core::ColorSpace rgb_encoding_{core::ColorSpace::srgb};
  // Document editing profile read from the owning window when the picker opens.
  core::ColorProfile profile_{core::ColorProfile::srgb};
  // Active artboard delivery profile, read with profile_ for gamut feedback.
  std::optional<core::ColorProfile> output_profile_{core::ColorProfile::srgb};
  double graphical_factor_{1.0};
  double graphical_offset_{};
  double accepted_stops_{};
  bool graphical_supported_{true};
  std::array<bool, 3> reset_slider_ranges_{true, true, true};
  bool exposure_active_{};
  bool mixed_color_{};
  QComboBox* encoding_{};
  CompactScrubbableSpinBox* exposure_{};
  std::array<QToolButton*, application::kColorModels.size()> mode_buttons_{};
  ColorPreview* preview_{};
  QLabel* gamut_{};
  std::array<HistoryColorButton*, 6> history_buttons_{};
  ScreenSamplerButton* sampler_{};
  std::vector<core::Color> history_;
  std::array<QLabel*, 4> labels_{};
  std::array<ColorComponentSlider*, 4> sliders_{};
  std::array<CompactScrubbableSpinBox*, 4> values_{};
  std::array<double, 4> minima_{};
  std::array<double, 4> maxima_{};
  // ICC-008 CMYK K ink row (grid row 3), shown only in the CMYK model.
  QLabel* black_label_{};
  ColorComponentSlider* black_slider_{};
  CompactScrubbableSpinBox* black_value_{};
  QString cmyk_profile_;  // Resolved document CMYK profile name; empty: uncalibrated.
  [[nodiscard]] QString cmyk_help() const;
  void refresh_black_row(bool cmyk, const QString& help, double default_black);
  std::array<CompactScrubbableSpinBox*, 4> rgba_{};
  std::array<QToolButton*, 2> rgba_mode_buttons_{};
  QLineEdit *hex_{}, *css_{};
  QPushButton *accept_{}, *cancel_{};
  bool rgba_normalized_{};
  bool refreshing_{};
  bool active_{};
  bool sampling_suspended_{};
  bool explicit_actions_{};
  SwatchHooks swatch_hooks_;
  QWidget* swatch_header_{};
  QLabel* swatch_header_label_{};
  QToolButton* swatch_unlink_{};
  QToolButton* swatch_tab_{};
  QStackedWidget* swatch_stack_{};
  QListWidget* swatch_list_{};
  QWidget* ink_row_{};
  QLabel* ink_name_{};
  CompactScrubbableSpinBox* ink_tint_{};
  QToolButton* ink_process_{};
};

}  // namespace vecto::ui::windows
