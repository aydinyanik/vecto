#pragma once
#include "collapsible_attribute_section.hpp"
#include "compact_appearance_color_control.hpp"
#include "component_animation_controls.hpp"
#include "edit_gesture.hpp"
#include "inspector_refresh.hpp"
#include "mixed_value_widgets.hpp"
#include "property_reset.hpp"
#include "speed_lines_inspector_layout.hpp"
#include "vecto/application/color_exposure.hpp"
#include "vecto/core/effect_animation.hpp"
#include <QtCore/QSignalBlocker>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QVBoxLayout>
#include <QtWidgets/QWidget>

namespace vecto::ui::windows {
// Speed Lines FX inspector: presets, layout, clear zone, line shape, color and
// boil/travel animation. Every authored value binds keys, Auto Key, Fields and reset.
class SpeedLinesEffectControls final : public QWidget {
 public:
  using SelectionProvider = std::function<std::vector<core::EffectSelection>(core::EffectType)>;
  SpeedLinesEffectControls(core::EditorServices&, SelectionProvider, std::function<void()> changed,
      std::function<void()> previewed, std::function<void(QString)> failed, QWidget* parent = nullptr);
  ~SpeedLinesEffectControls() override;
  [[nodiscard]] bool gestureActive() const;
  void setEffect(const core::EffectEntry*);
 private:
  using S = core::SpeedLinesSettings;
  using P = core::SpeedLinesPatch;
  struct Target { core::EffectSelection selection; S settings; std::optional<core::Uuid> center, path; };
  using Entries = std::vector<Target>;
  struct ColorControl { CompactAppearanceColorControl* control; const core::SpeedLinesColorSlot* slot; };
  [[nodiscard]] Entries targets() const;
  [[nodiscard]] std::vector<core::AnimationPropertyAddress> addresses(std::string_view property) const;
  void bind(QWidget*, const std::string& property);
  void add(QWidget*, std::string_view applies = {});
  // Builds and adds the control for a shared-table id; nullptr when the FX has none.
  QWidget* field(std::string_view id);
  QWidget* row(const QString& label, QWidget* field);
  QWidget* number(std::string_view id);
  QWidget* integer(std::string_view id);
  QWidget* sample_input();
  QWidget* picker(bool path);
  QWidget* presets();
  CompactAppearanceColorControl* color(const core::SpeedLinesColorSlot&);
  template <class T, std::size_t N>
  QWidget* combo(const char* label, const char* property, T S::*member, std::optional<T> P::*edit,
                 const std::array<std::string_view, N>& choices) {
    auto* field = new QComboBox(this);
    for (const auto choice : choices) field->addItem(QString::fromUtf8(choice.data(), qsizetype(choice.size())));
    field->setAccessibleName(QStringLiteral("Speed Lines ") + label); field->setPlaceholderText(QString(QChar(0x2014)));
    bind(field, property);
    updates_.push_back([field, member](const Entries& entries) {
      const auto first = entries.front().settings.*member;
      const bool mixed = std::ranges::any_of(entries, [&](const auto& t) { return t.settings.*member != first; });
      const QSignalBlocker blocker(field); field->setProperty("vectoMixed", mixed); field->setCurrentIndex(mixed ? -1 : int(first));
    });
    connect(field, qOverload<int>(&QComboBox::currentIndexChanged), this, [this, edit](int value) {
      if (refreshing_ || value < 0) return; P p; p.*edit = static_cast<T>(value); apply(patch(p));
    });
    bind_property_default(field, S{}.*member, [this, edit](T value) { P p; p.*edit = value; apply(patch(p)); });
    return row(label, field);
  }
  static core::EffectProperties patch(const P&);
  bool begin();
  bool stream(const core::EffectProperties&);
  void apply(const core::EffectProperties&);
  void preview_color(const core::SpeedLinesColorSlot&, core::Color, bool rgb_only = false);
  void release_stale_gesture();
  void finish(const core::ActionResult&);
  void refresh_values();
  void refresh();
  core::EditorServices& editor_;
  SelectionProvider selected_;
  std::function<void()> changed_, previewed_;
  std::function<void(QString)> failed_;
  QVBoxLayout* layout_{};
  AuthoredControlBindings bindings_;
  InspectorRefresh refresh_;
  bool active_{}, refreshing_{}, destroying_{};
  Entries gesture_start_;
  application::ColorExposureSession picker_sample_;
  EditGesture gesture_{editor_, [this](QString message) { failed_(std::move(message)); },
      [this](const core::ActionResult& result) { finish(result); }, [this] { gesture_start_.clear(); picker_sample_.clear(); }};
  std::vector<std::function<void(const Entries&)>> updates_;
  std::vector<std::pair<QWidget*, std::string>> visibility_;
  std::vector<ColorControl> colors_;
};
} // namespace vecto::ui::windows
