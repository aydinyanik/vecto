#include "neighborhood_named_presets.hpp"

namespace vecto::ui::windows {

std::vector<NamedNeighborhoodPreset> load_neighborhood_presets() {
  std::vector<NamedNeighborhoodPreset> result;
  for (const auto& value : QSettings{}.value(QStringLiteral("effects/neighborhoodPresets")).toList()) {
    if (result.size() >= 64) break;
    const auto map = value.toMap(); NamedNeighborhoodPreset entry;
    entry.name = map.value("name").toString().trimmed();
    bool valid = !entry.name.isEmpty() && entry.name.size() <= 80;
    const auto read = [&]<class T>(const char* name, T& field) {
      if (!map.contains(name)) { valid = false; return; }
      const auto stored = map.value(name);
      if constexpr (std::is_enum_v<T>) {
        const auto parsed = core::parse_neighborhood_enum<T>(stored.toString().toStdString());
        if (parsed) field = *parsed; else valid = false;
      } else if constexpr (std::is_same_v<T, bool>) field = stored.toBool();
      else { bool ok{}; field = stored.toDouble(&ok); valid = valid && ok; }
    };
#define NEIGHBORHOOD_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH) read(#MEMBER, entry.settings.MEMBER);
#include "vecto/core/neighborhood_fields.inc"
#undef NEIGHBORHOOD_FIELD
    const auto weights = map.value("weights").toList(), enabled = map.value("enabled").toList();
    if (weights.size() != core::kNeighborhoodCells || enabled.size() != core::kNeighborhoodCells) continue;
    for (std::size_t i = 0; i < core::kNeighborhoodCells; ++i) {
      bool ok{}; entry.settings.weights[i] = weights[qsizetype(i)].toDouble(&ok); valid = valid && ok;
      entry.settings.enabled[i] = enabled[qsizetype(i)].toBool();
    }
    if (valid && core::valid_neighborhood(entry.settings)) result.push_back(std::move(entry));
  }
  return result;
}

bool save_neighborhood_presets(const std::vector<NamedNeighborhoodPreset>& entries) {
  QVariantList list;
  for (const auto& entry : entries) {
    QVariantMap map; map["name"] = entry.name;
    const auto write = [&](const char* name, auto value) {
      if constexpr (std::is_enum_v<decltype(value)>) map[name] = QString::fromUtf8(core::neighborhood_enum_name(value));
      else map[name] = value;
    };
#define NEIGHBORHOOD_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH) write(#MEMBER, entry.settings.MEMBER);
#include "vecto/core/neighborhood_fields.inc"
#undef NEIGHBORHOOD_FIELD
    QVariantList weights, enabled;
    for (std::size_t i = 0; i < core::kNeighborhoodCells; ++i) {
      weights.push_back(entry.settings.weights[i]); enabled.push_back(entry.settings.enabled[i]);
    }
    map["weights"] = weights; map["enabled"] = enabled; list.push_back(map);
  }
  QSettings settings; settings.setValue(QStringLiteral("effects/neighborhoodPresets"), list); settings.sync();
  return settings.status() == QSettings::NoError;
}

}  // namespace vecto::ui::windows
