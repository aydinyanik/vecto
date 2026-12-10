#pragma once
#include "compact_appearance_color_control.hpp"
#include "component_animation_controls.hpp"
#include "edit_gesture.hpp"
#include "inspector_refresh.hpp"
#include "vecto/application/color_exposure.hpp"
#include "vecto/core/halftone_fx.hpp"
#include <QtWidgets/QVBoxLayout>
#include <array>
#include <memory>
#include <string_view>

class QLineEdit;
class QToolButton;

namespace vecto::ui::windows {
class FontFamilyPopup;
class HalftoneShapeSetControls;
class TypographyComboBox;
class TypographyFamilyButton;

// Inspector of the Halftone FX (Stylize). Rows that do not apply to the current
// mark choice (halftone_fx_parameter_applies) are hidden; a mixed selection shows
// every row that applies to any selected FX.
class HalftoneEffectControls final : public QWidget {
 public:
  using SelectionProvider = std::function<std::vector<core::EffectSelection>(core::EffectType)>;
  HalftoneEffectControls(core::EditorServices&, SelectionProvider, std::function<void()> changed,
      std::function<void()> previewed, std::function<void(QString)> failed, QWidget* parent = nullptr);
  ~HalftoneEffectControls() override;
  bool gestureActive() const;
  void setEffect(const core::EffectEntry*);

 private:
  struct Target {
    core::EffectSelection selection;
    core::HalftoneFxSettings settings;
    std::vector<core::Uuid> shapes;
  };
  using Entries = std::vector<Target>;
  Entries targets() const;
  std::vector<core::AnimationPropertyAddress> addresses(std::string_view) const;
  void bind(QWidget*, const std::string& property);
  QWidget* labelled(const QString& caption, QWidget* field);
  void show_when(QWidget*, std::string_view property);
  template <class T, std::size_t N>
  QWidget* add_choice(const QString& caption, const char* name, const std::array<std::string_view, N>& labels,
      T core::HalftoneFxSettings::* member, std::optional<T> core::HalftoneFxPatch::* edit);
  QWidget* add_shape_choice();
  QWidget* add_toggle(const QString& caption, const char* name, bool core::HalftoneFxSettings::* member,
      std::optional<bool> core::HalftoneFxPatch::* edit);
  QWidget* add_number(const core::HalftoneFxParameter&);
  QWidget* add_seed();
  QWidget* add_characters();
  QWidget* add_font_family();
  void add_font_style();
  void add_ink_color();
  bool begin_edit();
  void apply_discrete(const core::HalftoneFxPatch&);
  void apply_shapes(const std::function<std::vector<core::Uuid>(std::vector<core::Uuid>)>&);
  bool preview_font(const QString& family);
  void preview_color(core::Color, bool rgb_only = false);
  void refresh_color(const Entries&);
  void finish(const core::ActionResult&);
  void refresh_values();
  void refresh();
  core::EditorServices& editor_;
  SelectionProvider selected_;
  std::function<void()> changed_, previewed_;
  std::function<void(QString)> failed_;
  QVBoxLayout* layout_{};
  CompactAppearanceColorControl* ink_{};
  TypographyFamilyButton* font_family_{};
  FontFamilyPopup* font_popup_{};
  TypographyComboBox* font_weight_{};
  QToolButton* font_italic_{};
  std::unique_ptr<HalftoneShapeSetControls> shape_set_;
  AuthoredControlBindings bindings_;
  InspectorRefresh refresh_;
  bool active_{}, refreshing_{}, destroying_{};
  Entries gesture_start_;
  application::ColorExposureSession picker_sample_;
  EditGesture gesture_{editor_, [this](QString message) { failed_(std::move(message)); },
      [this](const core::ActionResult& result) { finish(result); },
      [this] { gesture_start_.clear(); picker_sample_.clear(); }};
  std::vector<std::function<void(const Entries&)>> updates_;
  // Rows shown only while their property applies to some selected FX.
  std::vector<std::pair<QWidget*, std::string>> conditional_;
};
} // namespace vecto::ui::windows
