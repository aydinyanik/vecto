#pragma once
#include "vecto/core/document_intents.hpp"
#include <QtCore/QSettings>
#include <QtCore/QStringList>
#include <QtCore/QUuid>
#include <QtCore/QVariant>
#include <vector>

namespace vecto::ui::windows {
struct ArtboardPreset final {
  QString id, name, category, group;
  double width{}, height{};
  core::ArtboardSettings settings;
  core::Color background{255,255,255,255};
  bool transparent{};
};
std::vector<ArtboardPreset> builtin_artboard_presets();
std::vector<ArtboardPreset> custom_artboard_presets();
bool save_custom_artboard_preset(QString name, const core::ArtboardIntent& board);
std::vector<ArtboardPreset> all_artboard_presets();
// Size presets carry page settings but never the artboard's delivery profile.
bool preset_settings_match(core::ArtboardSettings preset, const core::ArtboardSettings& board);
void apply_artboard_preset(core::ArtboardIntent& board, const ArtboardPreset& preset, bool use_units);
QString artboard_preset_dimensions(const ArtboardPreset& preset);
} // namespace vecto::ui::windows
