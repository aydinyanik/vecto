#pragma once
#include "vecto/core/neighborhood_filter.hpp"
#include <QtCore/QSettings>
#include <QtCore/QVariant>
#include <vector>

namespace vecto::ui::windows {
struct NamedNeighborhoodPreset { QString name; core::NeighborhoodSettings settings; };
std::vector<NamedNeighborhoodPreset> load_neighborhood_presets();
bool save_neighborhood_presets(const std::vector<NamedNeighborhoodPreset>& entries);
}  // namespace vecto::ui::windows
