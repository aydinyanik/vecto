#pragma once
#include "vecto/core/automation_deformers.hpp"
#include "vecto/core/effect_types.hpp"

#include <QtCore/QJsonArray>
#include <QtCore/QJsonObject>

#include <vector>

namespace vecto::core { struct EditorServices; }
namespace vecto_desktop::automation {
// The shared FX curve bridge: each FX kind's curves for the catalog, the read
// `effect_profiles` and the `points` of an `effect_edit` of kind `set_profile`.
[[nodiscard]] QJsonArray effect_profile_catalog(vecto::core::EffectType);
[[nodiscard]] QJsonObject describe_effect_profiles(vecto::core::EditorServices&, const QJsonObject& params);
[[nodiscard]] std::vector<vecto::core::DeformerRemapPoint> effect_profile_request(const QJsonObject& params);
}  // namespace vecto_desktop::automation
