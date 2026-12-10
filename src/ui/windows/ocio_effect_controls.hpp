#pragma once
#include "component_animation_controls.hpp"
#include "edit_gesture.hpp"
#include "inspector_refresh.hpp"
#include "vecto/core/ocio_effect.hpp"
#include <QtWidgets/QVBoxLayout>
#include <QtWidgets/QWidget>

class QLabel;
namespace vecto::ui::windows {
class OcioEffectControls final : public QWidget {
 public:
  using SelectionProvider = std::function<std::vector<core::EffectSelection>(core::EffectType)>;
  OcioEffectControls(core::EditorServices& editor, SelectionProvider selected,
      std::function<void()> changed, std::function<void()> previewed, std::function<void(QString)> failed,
      QWidget* parent = nullptr);
  ~OcioEffectControls() override;
  bool gestureActive() const;
  void setEffect(const core::EffectEntry* effect);
 private:
  using S = core::OcioEffectSettings;
  using P = core::OcioEffectPatch;
  struct Target { core::EffectSelection selection; S settings; };
  using Entries = std::vector<Target>;
  Entries targets() const;
  std::vector<core::AnimationPropertyAddress> addresses(std::string_view name) const;
  void bind(QWidget* field, const char* name, bool animated = true);
  static core::EffectProperties properties(const P& patch);
  void build();
  QWidget* text(const char*, const char*, std::string S::*, std::optional<std::string> P::*, bool file = false);
  QWidget* toggle(const char*, const char*, bool S::*, std::optional<bool> P::*);
  void group(const char*, std::initializer_list<core::EffectType>);
  void update_status();
  QWidget* number(const char* label, const char* name, double S::* member, std::optional<double> P::* edit, double low = 0);
  bool begin();
  bool stream(const core::EffectProperties& p);
  void apply(const core::EffectProperties& p);
  void finish(const core::ActionResult& result);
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
  EditGesture gesture_{editor_, [this](QString message) { failed_(std::move(message)); },
      [this](const core::ActionResult& result) { finish(result); }, [this] { gesture_start_.clear(); }};
  std::vector<std::function<void(const Entries&)>> updates_;
  core::EffectType type_{core::EffectType::unknown};
  QWidget* section_{};
  QVBoxLayout* section_layout_{};
  QLabel* status_{};
  std::optional<std::pair<core::EffectType,S>> checked_;
  std::vector<std::pair<QWidget*, std::vector<core::EffectType>>> sections_;
};
} // namespace vecto::ui::windows
