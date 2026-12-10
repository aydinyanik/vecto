#pragma once
#include "component_animation_controls.hpp"
#include "edit_gesture.hpp"
#include "histogram_controls.hpp"
#include "inspector_refresh.hpp"
#include "mixed_value_widgets.hpp"
#include "spline_profile_editor.hpp"
#include "../numeric_field_factory.hpp"
#include "vecto/core/auto_gain.hpp"
#include <QtWidgets/QVBoxLayout>

namespace vecto::ui::windows {
class AutoGainEffectControls final : public QWidget {
 public:
  using SelectionProvider = std::function<std::vector<core::EffectSelection>(core::EffectType)>;
  AutoGainEffectControls(core::EditorServices&, SelectionProvider, std::function<void()> changed,
      std::function<void()> previewed, std::function<void(QString)> failed, QWidget* parent = nullptr);
  ~AutoGainEffectControls() override;
  bool gestureActive() const;
  void setEffect(const core::EffectEntry*);
 private:
  using S = core::AutoGainSettings;
  using P = core::AutoGainPatch;
  struct Target { core::EffectSelection selection; S settings; };
  using Entries = std::vector<Target>;
  Entries targets() const;
  std::vector<core::AnimationPropertyAddress> addresses(std::string_view) const;
  std::vector<core::AnimationPropertyAddress> point_addresses() const;
  void bind(QWidget*, const char*);
  static core::EffectProperties properties(const P&);
  void add(QWidget*, std::function<bool(const S&)> visible = {});
  QWidget* number(const char* label, const char* name, double S::*, std::optional<double> P::*, double scale = 1);
  QWidget* check(const char* label, const char* name, bool S::*, std::optional<bool> P::*);
  void setup_remap();
  void refresh_histogram(const Entries&);
  bool begin();
  bool stream(const core::EffectProperties&);
  void apply(const core::EffectProperties&);
  void finish(const core::ActionResult&);
  void refresh_values();
  void refresh();
  core::EditorServices& editor_;
  SelectionProvider selected_;
  std::function<void()> changed_, previewed_;
  std::function<void(QString)> failed_;
  QVBoxLayout* layout_{};
  SplineProfileEditor* remap_{};
  HistogramControls* histogram_{};
  AuthoredControlBindings bindings_;
  InspectorRefresh refresh_;
  bool active_{}, refreshing_{}, destroying_{};
  Entries gesture_start_;
  EditGesture gesture_{editor_, [this](QString message) { failed_(std::move(message)); },
      [this](const core::ActionResult& result) { finish(result); }, [this] { gesture_start_.clear(); }};
  std::vector<std::function<void(const Entries&)>> updates_;
  std::vector<std::pair<QWidget*, std::function<bool(const S&)>>> visibility_;
};
}
