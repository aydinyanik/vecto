#pragma once
#include "object_reference_picker.hpp"
#include "vecto/core/appearance.hpp"
namespace vecto::ui::windows {
using EffectSourceMember = std::optional<std::optional<core::Uuid>> core::EffectProperties::*;
ObjectReferencePicker* make_fx_source_picker(core::EditorServices&, QWidget*, QString name, QString label,
    EffectSourceMember, std::function<void(const core::EffectProperties&)>, bool branches = true,
    std::function<void(const core::EffectProperties&)> preview = {});
}
