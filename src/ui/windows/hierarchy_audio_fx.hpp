#pragma once
#include "hierarchy_model.hpp"
#include "vecto/core/audio_fx.hpp"
#include <QtCore/QString>

class QMenu;

namespace vecto::ui::windows {
// The user-facing name of an audio effect kind (rows, menus, Attributes titles).
QString audio_effect_name(core::AudioEffectKind);
// The audio effect with this ID inside its (possibly shared) chain definition, or null.
const core::AudioEffect* find_audio_effect(const core::Document&, const core::Uuid& effect);
void audio_fx_row_values(HierarchyRowValues&, const core::EditorServices&, const HierarchyRowKey&);
core::AnimationPropertyAddress audio_fx_property(const core::Document&, const core::AudioFxSelection&, std::string_view);
void configure_audio_category(QMenu&, QWidget*, core::EditorServices&, std::function<void()>, std::function<void(QString)>);
void populate_audio_effect_menu(QMenu&, QWidget*, core::EditorServices&,
                               std::function<void()>, std::function<void(QString)>,
                               std::function<std::vector<core::AudioFxSelection>()> targets = {});
void add_audio_fx_action(QMenu&, QWidget* origin, core::EditorServices&, const QString& action_name,
                         std::function<void()> changed, std::function<void(QString)> error);
void show_audio_fx_menu(QWidget*, QPoint global, core::EditorServices&,
                       std::vector<core::AudioFxSelection>, bool add_only,
                       std::function<void()> changed, std::function<void(QString)> error);
} // namespace vecto::ui::windows
