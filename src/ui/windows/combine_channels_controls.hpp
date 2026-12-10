#pragma once
// The Combine Channels node's settings (docs/features/procedural-materials.md, section 4.1):
// which channel of its Red, Green, Blue and Alpha inputs each output channel takes.

#include "component_animation_controls.hpp"
#include "edit_gesture.hpp"
#include "inspector_refresh.hpp"

#include "vecto/core/combine_channels_effect.hpp"

#include <QtWidgets/QVBoxLayout>

class QComboBox;

namespace vecto::ui::windows {

class CombineChannelsControls final : public QWidget {
 public:
  using SelectionProvider = std::function<std::vector<core::EffectSelection>(core::EffectType)>;
  CombineChannelsControls(core::EditorServices&, SelectionProvider, std::function<void()> changed,
                          std::function<void()> previewed, std::function<void(QString)> failed,
                          QWidget* parent = nullptr);
  ~CombineChannelsControls() override;
  bool gestureActive() const;
  void setEffect(const core::EffectEntry*);

 private:
  using Source = core::CombineChannelsSource;
  struct Target {
    core::EffectSelection selection;
    core::CombineChannelsSettings settings;
  };
  using Entries = std::vector<Target>;
  Entries targets() const;
  std::vector<core::AnimationPropertyAddress> addresses(std::string_view) const;
  void bind(QWidget*, const std::string& property);
  // One output channel's source row: `member` of the settings, `patch` of the edit.
  void channel(const QString& label, const std::string& property, Source core::CombineChannelsSettings::*member,
               std::optional<Source> core::CombineChannelsPatch::*patch);
  void apply(const core::EffectProperties&);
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
  EditGesture gesture_{editor_, [this](QString message) { failed_(std::move(message)); },
                       [this](const core::ActionResult& result) { finish(result); }, [this] { gesture_start_.clear(); }};
  std::vector<std::function<void(const Entries&)>> updates_;
};

}  // namespace vecto::ui::windows
