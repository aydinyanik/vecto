#pragma once

#include "vecto/core/spectral_refraction.hpp"
#include <cstddef>
#include <optional>

class QWidget;
namespace vecto::core { struct EditorServices; struct EffectEntry; struct EffectSelection; }
namespace vecto::ui::windows {
// Window/session-owned navigation state. Never part of the document or an animation track.
[[nodiscard]] std::optional<std::size_t> spectral_light_index(
    const QWidget&, const core::EditorServices&, const core::EffectEntry&);
void select_spectral_light(const QWidget&, const core::EditorServices&, const core::Uuid& effect,
                           const core::Uuid& light);
// The selected component (a Spectral light, a Lens Flare element) of an FX in this
// window and document session; transient navigation state shared by the canvas
// and the inspector.
[[nodiscard]] std::optional<core::Uuid> selected_effect_component(const QWidget&, const core::EditorServices&,
                                                                  const core::Uuid& effect);
void select_effect_component(const QWidget&, const core::EditorServices&, const core::Uuid& effect,
                             const core::Uuid& component);
// Same owner-lock/definition eligibility as the effect's authored scalar commands.
[[nodiscard]] bool spectral_effect_editable(const core::EditorServices&, const core::EffectSelection&);
}
