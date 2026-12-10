#pragma once

#include "vecto/core/document.hpp"
#include <QString>
#include <array>
#include <algorithm>
#include <unordered_set>

namespace vecto::ui::windows {

// Use authored input topology, not sampled visibility/enabled values: playback
// must not rebuild the inspector when an input is temporarily bypassed.
bool growth_has_curve_inputs(const core::Document& document,
                                    const core::GenerateModifierIntent& owner);

std::ptrdiff_t growth_section_rank(std::string_view property);

QString growth_tooltip(std::string_view property);

} // namespace vecto::ui::windows
