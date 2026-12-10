#include "artboard_presets.hpp"

namespace vecto::ui::windows {

std::vector<ArtboardPreset> builtin_artboard_presets() {
  using U = core::LengthUnit;
  std::vector<ArtboardPreset> result;
  const auto add = [&](const char* id, const char* name, const char* category, const char* group,
                       double w, double h, U unit, double ppi = 96) {
    result.push_back({QString::fromLatin1(id), QString::fromLatin1(name),
        QString::fromLatin1(category), QString::fromLatin1(group),
        core::length_to_pixels(w,unit), core::length_to_pixels(h,unit), {unit,ppi,{},{}}});
  };
  add("a0","A0","Print","ISO",841,1189,U::millimeters,300);
  add("a1","A1","Print","ISO",594,841,U::millimeters,300);
  add("a2","A2","Print","ISO",420,594,U::millimeters,300);
  add("a3","A3","Print","ISO",297,420,U::millimeters,300);
  add("a4","A4","Print","ISO",210,297,U::millimeters,300);
  add("a5","A5","Print","ISO",148,210,U::millimeters,300);
  add("a6","A6","Print","ISO",105,148,U::millimeters,300);
  add("letter","Letter","Print","US",8.5,11,U::inches,300);
  add("legal","Legal","Print","US",8.5,14,U::inches,300);
  add("tabloid","Tabloid","Print","US",11,17,U::inches,300);
  add("square","Square post","Social","Social",1080,1080,U::pixels);
  add("portrait","Portrait post","Social","Social",1080,1350,U::pixels);
  add("story","Story / Reel","Social","Social",1080,1920,U::pixels);
  add("social-cover","Social cover","Social","Social",1500,500,U::pixels);
  add("web-desktop","Desktop","Web & devices","Web",1440,900,U::pixels);
  add("web-hd","Desktop HD","Web & devices","Web",1920,1080,U::pixels);
  add("tablet","Tablet","Web & devices","Devices",768,1024,U::pixels);
  add("phone","Phone","Web & devices","Devices",390,844,U::pixels);
  add("hd","HD 720p","Video","Widescreen (16:9)",1280,720,U::pixels);
  add("full-hd","Full HD","Video","Widescreen (16:9)",1920,1080,U::pixels);
  add("qhd","QHD 1440p","Video","Widescreen (16:9)",2560,1440,U::pixels);
  add("uhd","4K UHD","Video","Widescreen (16:9)",3840,2160,U::pixels);
  add("8k-uhd","8K UHD","Video","Widescreen (16:9)",7680,4320,U::pixels);
  add("ultrawide-hd","Ultrawide Full HD","Video","Ultrawide (21:9)",2560,1080,U::pixels);
  add("ultrawide-qhd","Ultrawide QHD","Video","Ultrawide (21:9)",3440,1440,U::pixels);
  add("ultrawide-5k","Ultrawide 5K2K","Video","Ultrawide (21:9)",5120,2160,U::pixels);
  add("dci-2k-flat","2K DCI Flat","Video","Cinema Flat (1.85:1)",1998,1080,U::pixels);
  add("dci-4k-flat","4K DCI Flat","Video","Cinema Flat (1.85:1)",3996,2160,U::pixels);
  add("dci-2k-scope","2K DCI Scope","Video","Cinema Scope (2.39:1)",2048,858,U::pixels);
  add("dci-4k-scope","4K DCI Scope","Video","Cinema Scope (2.39:1)",4096,1716,U::pixels);
  add("dci-2k","2K DCI","Video","DCI full container",2048,1080,U::pixels);
  add("dci","4K DCI","Video","DCI full container",4096,2160,U::pixels);
  add("square-video","Square video","Video","Square (1:1)",1080,1080,U::pixels);
  add("portrait-video","Portrait video","Video","Vertical (4:5)",1080,1350,U::pixels);
  add("vertical-hd","Vertical Full HD","Video","Vertical (9:16)",1080,1920,U::pixels);
  add("vertical-uhd","Vertical 4K UHD","Video","Vertical (9:16)",2160,3840,U::pixels);
  return result;
}

std::vector<ArtboardPreset> custom_artboard_presets() {
  std::vector<ArtboardPreset> result;
  const auto values = QSettings().value(QStringLiteral("artboard/customPresets")).toList();
  for (const auto& value : values) {
    if (result.size() >= 64) break;
    const auto map = value.toMap();
    const auto unit = core::parse_length_unit(map.value("unit").toString().toStdString());
    const auto color = core::parse_color_serialized(map.value("background").toString().toStdString());
    if (!unit || !color) continue;
    ArtboardPreset preset{map.value("id").toString(),map.value("name").toString(),
        QStringLiteral("My presets"),QStringLiteral("My presets"),map.value("width").toDouble(),
        map.value("height").toDouble(),{*unit,map.value("ppi").toDouble(),{},{}},*color,
        map.value("transparent").toBool()};
    const auto edges = [&](const char* key, core::PageEdges& target) {
      const auto sides = map.value(key).toList();
      if (sides.size() != 4) return false;
      target = {sides[0].toDouble(),sides[1].toDouble(),sides[2].toDouble(),sides[3].toDouble()};
      return true;
    };
    if (preset.id.isEmpty() || preset.name.isEmpty() || preset.name.size()>80 ||
        !edges("bleed",preset.settings.bleed) || !edges("margins",preset.settings.margins) ||
        !core::valid_artboard_settings(preset.settings,preset.width,preset.height)) continue;
    result.push_back(std::move(preset));
  }
  return result;
}

bool save_custom_artboard_preset(QString name, const core::ArtboardIntent& board) {
  auto saved = custom_artboard_presets();
  name = name.trimmed();
  if (name.isEmpty() || name.size()>80 || saved.size()>=64 ||
      !core::valid_artboard_settings(board.settings,board.width,board.height)) return false;
  saved.push_back({QUuid::createUuid().toString(QUuid::WithoutBraces),name,
      QStringLiteral("My presets"),QStringLiteral("My presets"),board.width,board.height,
      board.settings,board.background,board.transparent_background});
  QVariantList values;
  const auto sides = [](core::PageEdges e) { return QVariantList{e.top,e.right,e.bottom,e.left}; };
  for (const auto& preset : saved) {
    values.push_back(QVariantMap{{"id",preset.id},{"name",preset.name},{"width",preset.width},
        {"height",preset.height},{"unit",QString::fromLatin1(core::length_unit_symbol(preset.settings.unit).data())},
        {"ppi",preset.settings.resolution_ppi},{"bleed",sides(preset.settings.bleed)},
        {"margins",sides(preset.settings.margins)},
        {"background",QString::fromStdString(core::color_serialized(preset.background))},
        {"transparent",preset.transparent}});
  }
  QSettings settings; settings.setValue(QStringLiteral("artboard/customPresets"),values); settings.sync();
  return settings.status()==QSettings::NoError;
}

std::vector<ArtboardPreset> all_artboard_presets() {
  auto presets=builtin_artboard_presets();
  for(auto& preset:custom_artboard_presets()) presets.push_back(std::move(preset));
  return presets;
}

bool preset_settings_match(core::ArtboardSettings preset, const core::ArtboardSettings& board) {
  preset.output_profile=board.output_profile; preset.output_icc=board.output_icc; return preset==board;
}

void apply_artboard_preset(core::ArtboardIntent& board, const ArtboardPreset& preset, bool use_units) {
  const auto unit=board.settings.unit; const auto output=board.settings.output_profile;
  const auto output_icc=board.settings.output_icc;
  board.width=preset.width; board.height=preset.height; board.settings=preset.settings;
  board.settings.output_profile=output; // Delivery profile is not part of a size preset.
  board.settings.output_icc=output_icc;
  if (!use_units) board.settings.unit=unit;
  board.background=preset.background; board.transparent_background=preset.transparent;
}

QString artboard_preset_dimensions(const ArtboardPreset& preset) {
  const auto unit=preset.settings.unit;
  return QStringLiteral("%1 × %2 %3").arg(core::length_from_pixels(preset.width,unit),0,'g',6)
      .arg(core::length_from_pixels(preset.height,unit),0,'g',6)
      .arg(QString::fromLatin1(core::length_unit_symbol(unit).data()));
}

}  // namespace vecto::ui::windows
