#include "text_font_preferences.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/property_commands.hpp"
#include "vecto/core/text_commands.hpp"

namespace vecto::ui::windows {

void restore_text_creation_font(core::EditorServices& editor) {
  QSettings settings;
  const auto recents=settings.value(QStringLiteral("fontPicker/recent")).toStringList();
  const auto fallback=recents.isEmpty()
      ? QFontDatabase::systemFont(QFontDatabase::GeneralFont).family() : recents.front();
  core::FontRequest font;
  font.family=settings.value(QStringLiteral("fontPicker/lastFamily"),fallback).toString().toStdString();
  font.style=settings.value(QStringLiteral("fontPicker/lastStyle"),QStringLiteral("Regular")).toString().toStdString();
  font.weight=std::clamp(settings.value(QStringLiteral("fontPicker/lastWeight"),400.0).toDouble(),1.0,1000.0);
  font.stretch=static_cast<std::uint16_t>(std::clamp(settings.value(QStringLiteral("fontPicker/lastStretch"),100).toInt(),1,1000));
  (void)editor.text.set_text_creation_font(std::move(font));
}

void remember_text_creation_font(core::EditorServices& editor) {
  auto font=editor.text.text_creation_font();
  for (const auto& property:editor.properties.common_properties("text.font.")) {
    if (!property.common_value || property.mixed) continue;
    if (property.id==core::kTextFontFamily) font.family=std::get<std::string>(*property.common_value);
    else if (property.id==core::kTextFontStyle) font.style=std::get<std::string>(*property.common_value);
    else if (property.id==core::kTextFontWeight) font.weight=std::get<double>(*property.common_value);
    else if (property.id==core::kTextFontStretch) font.stretch=static_cast<std::uint16_t>(std::get<double>(*property.common_value));
  }
  if (!editor.text.set_text_creation_font(font).ok) return;
  QSettings settings;
  settings.setValue(QStringLiteral("fontPicker/lastFamily"),QString::fromStdString(font.family));
  settings.setValue(QStringLiteral("fontPicker/lastStyle"),QString::fromStdString(font.style));
  settings.setValue(QStringLiteral("fontPicker/lastWeight"),font.weight);
  settings.setValue(QStringLiteral("fontPicker/lastStretch"),font.stretch);
}

}  // namespace vecto::ui::windows
