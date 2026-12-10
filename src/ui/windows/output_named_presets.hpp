#pragma once
#include <algorithm>
#include "vecto/application/lottie_delivery.hpp"
#include "vecto/application/output_batch.hpp"
#include <QtCore/QSettings>
#include <QtCore/QVariant>

namespace vecto::ui::windows {
// Portable settings bundles. Destination folders and selected document IDs are
// deliberately outside a preset; applying one edits only the panel draft.
struct NamedOutputPreset final {
  QString name;
  core::RasterExportPreset output;
  int range_mode{};
  application::OutputFrameRange range{0,299,1};
  int collision{3};  // core::RenderCollision::overwrite
  QString filename{QStringLiteral("{artboard}")};
  bool builtin{};
};
inline std::vector<NamedOutputPreset> load_output_presets() {
  NamedOutputPreset draft; draft.name=QStringLiteral("Draft preview"); draft.output.scale=.25; draft.builtin=true;
  NamedOutputPreset full; full.name=QStringLiteral("Illustration · Full size"); full.builtin=true;
  NamedOutputPreset exr; exr.name=QStringLiteral("OpenEXR · Compositing"); exr.output.format=core::OutputFormat::exr;
  exr.range_mode=1; exr.builtin=true;
  std::vector<NamedOutputPreset> result{draft,full,exr};
  const auto saved=QSettings{}.value(QStringLiteral("render/namedOutputPresets")).toList();
  for(const auto& value:saved) {
    if(result.size()>=64) break;
    const auto map=value.toMap(); NamedOutputPreset entry;
    entry.name=map.value("name").toString().trimmed();
    entry.output.scale=map.value("scale",1.).toDouble();
    entry.output.sizing=static_cast<core::OutputSizing>(map.value("sizing",0).toInt());
    entry.output.exact_pixels=map.value("pixels",1).toUInt();
    entry.output.format=static_cast<core::OutputFormat>(map.value("format",0).toInt());
    entry.output.jpeg_quality=map.value("jpegQuality",95).toUInt();
    entry.output.png_compression_level=map.value("pngCompressionLevel",6).toUInt();
    entry.output.bit_depth=map.value("bitDepth",8).toUInt();
    entry.output.exr_full_float=map.value("exrFullFloat",false).toBool();
    entry.output.exr_compression=static_cast<core::ExrCompression>(map.value("exrCompression",2).toInt());
    entry.output.exr_dwa_compression_level=map.value("exrDwaCompressionLevel",45.).toDouble();
    entry.output.svg_raster_scale=map.value("svgRasterScale",1.).toDouble();
    entry.output.pixel_snap=static_cast<core::PixelSnap>(std::clamp(map.value("pixelSnap",0).toInt(),0,2));
    entry.output.antialiasing=map.value("antialiasing",true).toBool();
    entry.output.upscale=static_cast<std::uint32_t>(std::clamp(map.value("upscale",1).toInt(),1,
        static_cast<int>(core::kMaximumOutputUpscale)));
    entry.output.sprite_sheet=map.value("spriteSheet",false).toBool();
    entry.output.sprite_columns=static_cast<std::uint32_t>(std::clamp(map.value("spriteColumns",0).toInt(),0,
        static_cast<int>(core::kMaximumSpriteColumns)));
    entry.output.sprite_padding=static_cast<std::uint32_t>(std::clamp(map.value("spritePadding",0).toInt(),0,
        static_cast<int>(core::kMaximumSpritePadding)));
    auto& av1=entry.output.av1;
    const auto video=map.value("av1").toMap();
    av1.container=static_cast<core::Av1Container>(video.value("container",0).toUInt());
    av1.rate_control=static_cast<core::Av1RateControl>(video.value("rateControl",0).toUInt());
    av1.quality=video.value("quality",30).toUInt(); av1.bitrate_kbps=video.value("bitrate",4000).toUInt();
    av1.speed=video.value("speed",6).toUInt(); av1.bit_depth=video.value("bitDepth",10).toUInt();
    av1.chroma=static_cast<core::Av1Chroma>(video.value("chroma",0).toUInt());
    av1.keyframe_interval=video.value("keyframeInterval",240).toUInt(); av1.lookahead=video.value("lookahead",25).toUInt();
    av1.tune=static_cast<core::Av1Tune>(video.value("tune",0).toUInt());
    av1.adaptive_quantization=video.value("adaptiveQuantization",0).toUInt();
    av1.tile_columns=video.value("tileColumns",0).toUInt(); av1.tile_rows=video.value("tileRows",0).toUInt();
    av1.threads=video.value("threads",0).toUInt();
    av1.row_multithreading=video.value("rowMultithreading",true).toBool();
    av1.error_resilient=video.value("errorResilient",false).toBool();
    const auto ffmpeg=map.value("ffmpeg").toMap();
    entry.output.ffmpeg.encoder=ffmpeg.value("encoder",QStringLiteral("rawvideo")).toString().toStdString();
    entry.output.ffmpeg.codec=ffmpeg.value("codec",QStringLiteral("rawvideo")).toString().toStdString();
    entry.output.ffmpeg.container=ffmpeg.value("container",QStringLiteral("nut")).toString().toStdString();
    entry.output.ffmpeg.bitrate_kbps=ffmpeg.value("bitrate",4000).toUInt();
    entry.range_mode=map.value("rangeMode",0).toInt();
    entry.range={map.value("start",0).toInt(),map.value("end",299).toInt(),map.value("step",1).toInt()};
    entry.collision=map.value("collision",0).toInt(); entry.filename=map.value("filename",QStringLiteral("{artboard}")).toString();
    if(entry.name.isEmpty() || entry.name.size()>80 || !core::valid_output_preset(entry.output) ||
        entry.range_mode<0 || entry.range_mode>2 || entry.range.step<1 || entry.range.end<entry.range.start ||
        entry.collision<0 || entry.collision>3 || entry.filename.isEmpty() || entry.filename.size()>180) continue;
    result.push_back(std::move(entry));
  }
  return result;
}
inline bool save_output_presets(const std::vector<NamedOutputPreset>& entries) {
  QVariantList list;
  for(const auto& entry:entries) if(!entry.builtin) {
    QVariantMap map;
    map["name"]=entry.name; map["scale"]=entry.output.scale; map["sizing"]=static_cast<int>(entry.output.sizing);
    map["pixels"]=entry.output.exact_pixels; map["format"]=static_cast<int>(entry.output.format);
    map["jpegQuality"]=entry.output.jpeg_quality; map["pngCompressionLevel"]=entry.output.png_compression_level; map["bitDepth"]=entry.output.bit_depth;
    map["exrFullFloat"]=entry.output.exr_full_float; map["exrCompression"]=static_cast<int>(entry.output.exr_compression);
    map["exrDwaCompressionLevel"]=entry.output.exr_dwa_compression_level;
    map["svgRasterScale"]=entry.output.svg_raster_scale;
    map["pixelSnap"]=static_cast<int>(entry.output.pixel_snap);
    map["antialiasing"]=entry.output.antialiasing;
    map["upscale"]=entry.output.upscale;
    map["spriteSheet"]=entry.output.sprite_sheet;
    map["spriteColumns"]=entry.output.sprite_columns;
    map["spritePadding"]=entry.output.sprite_padding;
    const auto& av1=entry.output.av1;
    map["av1"]=QVariantMap{{"container",static_cast<int>(av1.container)},{"rateControl",static_cast<int>(av1.rate_control)},
        {"quality",av1.quality},{"bitrate",av1.bitrate_kbps},{"speed",av1.speed},{"bitDepth",av1.bit_depth},
        {"chroma",static_cast<int>(av1.chroma)},{"keyframeInterval",av1.keyframe_interval},{"lookahead",av1.lookahead},
        {"tune",static_cast<int>(av1.tune)},{"adaptiveQuantization",av1.adaptive_quantization},
        {"tileColumns",av1.tile_columns},{"tileRows",av1.tile_rows},{"threads",av1.threads},
        {"rowMultithreading",av1.row_multithreading},{"errorResilient",av1.error_resilient}};
    const auto& ffmpeg=entry.output.ffmpeg;
    map["ffmpeg"]=QVariantMap{{"encoder",QString::fromStdString(ffmpeg.encoder)},
        {"codec",QString::fromStdString(ffmpeg.codec)},{"container",QString::fromStdString(ffmpeg.container)},
        {"bitrate",ffmpeg.bitrate_kbps}};
    map["rangeMode"]=entry.range_mode; map["start"]=entry.range.start; map["end"]=entry.range.end; map["step"]=entry.range.step;
    map["collision"]=entry.collision; map["filename"]=entry.filename; list.push_back(map);
  }
  QSettings settings; settings.setValue(QStringLiteral("render/namedOutputPresets"),list); settings.sync();
  return settings.status()==QSettings::NoError;
}
// LOTTIE-008 export recipes use the same application-preference store, read-only
// built-ins and 64-entry bound. Destinations and document IDs are never recipe state.
inline std::vector<application::LottieRecipe> load_lottie_recipes() {
  auto result=application::builtin_lottie_recipes();
  for(const auto& value:QSettings{}.value(QStringLiteral("lottie/namedRecipes")).toStringList()) {
    if(result.size()>=application::lottie_recipe_limit)break;
    auto recipe=application::parse_lottie_recipe(value.toStdString());
    if(recipe && std::ranges::none_of(result,[&](const auto& entry){return entry.name==recipe->name;}))result.push_back(std::move(*recipe));
  }
  return result;
}
inline bool save_lottie_recipes(const std::vector<application::LottieRecipe>& entries) {
  QStringList list;
  for(const auto& entry:entries)if(!entry.builtin)list.push_back(QString::fromStdString(application::lottie_recipe_text(entry)));
  QSettings settings;settings.setValue(QStringLiteral("lottie/namedRecipes"),list);settings.sync();
  return settings.status()==QSettings::NoError;
}
}
