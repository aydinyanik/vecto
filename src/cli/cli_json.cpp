#include "cli_json.hpp"
#include "cli_plan.hpp"
#include "vecto/application/output_batch.hpp"
#include "vecto/core/artboard_render_settings.hpp"
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <iostream>

namespace vecto::cli {
namespace {
QString text(std::string_view value) {
  return QString::fromUtf8(value.data(),static_cast<qsizetype>(value.size()));
}
QString path(const std::filesystem::path& value) { return text(path_utf8(value)); }
QString frame_mode(core::RenderFrameMode mode) {
  switch(mode) {
    case core::RenderFrameMode::current: return QStringLiteral("current");
    case core::RenderFrameMode::timeline: return QStringLiteral("timeline");
    case core::RenderFrameMode::custom: return QStringLiteral("custom");
  }
  return QStringLiteral("invalid");
}
QString collision(core::RenderCollision value) {
  switch(value) {
    case core::RenderCollision::stop: return QStringLiteral("stop");
    case core::RenderCollision::rename: return QStringLiteral("rename");
    case core::RenderCollision::skip: return QStringLiteral("skip");
    case core::RenderCollision::overwrite: return QStringLiteral("overwrite");
  }
  return QStringLiteral("invalid");
}
QJsonObject values_json(const core::ArtboardRenderValues& values) {
  const auto& p=values.output_preset;
  return {{"logicalWidth",values.width},{"logicalHeight",values.height},{"fps",values.timeline.fps},
    {"format",text(core::output_format_name(p.format))},{"sizing",text(core::output_sizing_name(p.sizing))},
    {"scale",p.scale},{"exactPixels",static_cast<qint64>(p.exact_pixels)},
    {"bitDepth",static_cast<qint64>(p.bit_depth)},{"jpegQuality",static_cast<qint64>(p.jpeg_quality)},
    {"pngCompression",static_cast<qint64>(p.png_compression_level)},
    {"exrCompression",text(core::exr_compression_name(p.exr_compression))},
    {"exrPrecision",p.exr_full_float?QStringLiteral("float"):QStringLiteral("half")},
    {"svgRasterScale",p.svg_raster_scale},
    {"pixelSnap",text(core::pixel_snap_name(p.pixel_snap))},{"antialiasing",p.antialiasing},
    {"upscale",static_cast<qint64>(p.upscale)},{"spriteSheet",p.sprite_sheet},
    {"spriteColumns",static_cast<qint64>(p.sprite_columns)},{"spritePadding",static_cast<qint64>(p.sprite_padding)},
    {"transparentBackground",values.transparent_background},
    {"av1",QJsonObject{{"container",p.av1.container==core::Av1Container::mp4?"mp4":"webm"},
      {"quality",static_cast<qint64>(p.av1.quality)},{"bitrateKbps",static_cast<qint64>(p.av1.bitrate_kbps)},
      {"speed",static_cast<qint64>(p.av1.speed)},{"bitDepth",static_cast<qint64>(p.av1.bit_depth)}}},
    {"ffmpeg",QJsonObject{{"encoder",text(p.ffmpeg.encoder)},{"codec",text(p.ffmpeg.codec)},
      {"container",text(p.ffmpeg.container)},{"bitrateKbps",static_cast<qint64>(p.ffmpeg.bitrate_kbps)}}}};
}
std::string encoded(const QJsonObject& value) {
  return QJsonDocument(value).toJson(QJsonDocument::Compact).toStdString();
}
}
std::string inspection_json(const core::Document& document) {
  QJsonArray boards;
  for(const auto& board:document.artboards()) {
    QJsonArray settings;
    for(const auto& setting:board.render_settings) {
      auto entry=values_json(core::render_setting_values(board,setting));
      const auto& request=setting.request;
      entry.insert("id",text(setting.id.text())); entry.insert("name",text(setting.name));
      entry.insert("active",!setting.inactive); entry.insert("batchSelected",setting.batch_selected);
      entry.insert("frameMode",frame_mode(request.frames));
      const auto values=core::render_setting_values(board,setting);
      entry.insert("start",static_cast<qint64>(request.frames==core::RenderFrameMode::timeline?values.timeline.playback_start:request.start));
      entry.insert("end",static_cast<qint64>(request.frames==core::RenderFrameMode::timeline?values.timeline.playback_end:request.end));
      entry.insert("step",static_cast<qint64>(request.step));
      entry.insert("outputDirectory",text(request.directory)); entry.insert("filename",text(request.filename));
      entry.insert("existing",collision(request.collision)); entry.insert("otioSidecar",request.otio_sidecar);
      settings.append(entry);
    }
    boards.append(QJsonObject{{"id",text(board.id.text())},{"name",text(board.name)},
      {"batchSelected",board.batch_selected},{"renderSettings",settings}});
  }
  return encoded({{"schema",1},{"type","inspection"},{"artboards",boards}});
}
std::string plan_json(const RenderPlan& plan) {
  QJsonArray targets;
  for(const auto& target:plan.targets) {
    auto entry=values_json(target.values);
    QJsonArray files;
    for(const auto& destination:target.destinations) files.append(path(destination));
    entry.insert("artboardId",text(target.artboard.text())); entry.insert("artboard",text(target.artboard_name));
    entry.insert("renderSettingId",text(target.setting.text())); entry.insert("renderSetting",text(target.setting_name));
    entry.insert("width",static_cast<qint64>(target.width)); entry.insert("height",static_cast<qint64>(target.height));
    entry.insert("start",target.start); entry.insert("end",target.end); entry.insert("step",target.step);
    entry.insert("samples",static_cast<qint64>(target.samples)); entry.insert("numbered",target.numbered);
    entry.insert("videoFps",target.values.timeline.fps/target.step);
    entry.insert("existing",collision(target.request.collision)); entry.insert("requestedDestinations",files);
    entry.insert("otioSidecar",target.request.otio_sidecar);
    if(!target.channel.empty()) {
      entry.insert("channel",QString::fromStdString(target.channel)); entry.insert("channelData",target.channel_data);
    }
    if(target.request.otio_sidecar) {
      auto sidecar=target.prefix; sidecar+=".otio";
      entry.insert("requestedSidecarDestinations",QJsonArray{path(sidecar)});
      entry.insert("sidecarExisting",QStringLiteral("stop"));
    }
    targets.append(entry);
  }
  return encoded({{"schema",1},{"type","plan"},{"document",path(plan.document)},
    {"validation","metadata-only"},{"resourcesValidated",false},{"rendererValidated",false},
    {"codecsValidated",false},{"renamePathsFinal",false},
    {"samples",static_cast<qint64>(plan.samples)},{"targets",targets}});
}
std::string summary_json(const application::OutputJobSummary& summary,int exit_code) {
  QJsonArray files,sidecars;
  for(const auto& file:summary.files) {
    files.append(QJsonObject{{"artboardId",text(file.artboard.text())},{"renderSettingId",text(file.render_setting.text())},
      {"name",text(file.name)},{"state",text(file.state)},{"diagnostic",text(file.diagnostic)},
      {"requested",path(file.requested)},{"destination",path(file.destination)},
      {"width",static_cast<qint64>(file.size.width)},{"height",static_cast<qint64>(file.size.height)},
      {"frame",static_cast<qint64>(file.frame)},{"format",text(core::output_format_name(file.preset.format))}});
  }
  for(const auto& sidecar:summary.sidecars) sidecars.append(QJsonObject{
    {"destination",path(sidecar.destination)},{"state",text(sidecar.state)},{"diagnostic",text(sidecar.diagnostic)}});
  return encoded({{"schema",1},{"type","result"},{"job",text(summary.job.text())},
    {"state",text(summary.state)},{"diagnostic",text(summary.diagnostic)},
    {"exitCode",exit_code},{"resumable",false},{"manifest",path(summary.manifest)},
    {"files",files},{"sidecars",sidecars}});
}
std::string progress_json(std::string_view phase,std::size_t completed,std::size_t total) {
  return encoded({{"schema",1},{"type","progress"},{"phase",text(phase)},
    {"completed",static_cast<qint64>(completed)},{"total",static_cast<qint64>(total)}});
}
void print_inspection(const core::Document& document,bool json) {
  if(json) { std::cout<<inspection_json(document)<<'\n'; return; }
  for(const auto& board:document.artboards()) {
    std::cout<<board.name<<" ["<<board.id.text()<<"]"<<(board.batch_selected?" [batch]":"")<<'\n';
    for(const auto& setting:board.render_settings)
      std::cout<<"  "<<setting.name<<" ["<<setting.id.text()<<"]"<<(!setting.inactive?" [active]":"")
          <<(setting.batch_selected?" [batch]":"")<<" — "
          <<core::output_format_name(core::render_setting_values(board,setting).output_preset.format)<<'\n';
  }
}
void print_plan(const RenderPlan& plan,bool json) {
  if(json) { std::cout<<plan_json(plan)<<'\n'; return; }
  std::cout<<"Metadata-only plan: "<<plan.targets.size()<<" settings, "<<plan.samples<<" samples\n";
  for(const auto& target:plan.targets) {
    std::cout<<target.artboard_name<<" / "<<target.setting_name<<(target.channel.empty()?"":" / "+target.channel)
        <<": "<<target.width<<'x'<<target.height<<' '
        <<core::output_format_name(target.values.output_preset.format)<<", frames "<<target.start<<':'<<target.end
        <<" step "<<target.step<<" ("<<target.samples<<" samples)\n";
    for(const auto& destination:target.destinations) std::cout<<"  "<<path_utf8(destination)<<'\n';
    if(target.request.otio_sidecar) {
      auto sidecar=target.prefix; sidecar+=".otio";
      std::cout<<"  "<<path_utf8(sidecar)<<" (OTIO sidecar; no overwrite)\n";
    }
  }
  std::cout<<"Resource, renderer and codec qualification occurs during rendering. Rename paths may change.\n";
}
}
