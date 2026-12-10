#include "automation_output.hpp"
#include "automation_protocol.hpp"
#include "../windows/output_named_presets.hpp"
#include "vecto/application/output.hpp"
#include "vecto/application/output_channels.hpp"
#include "vecto/core/artboard_commands.hpp"
#include "vecto/core/artboard_render_settings.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include <QtCore/QJsonArray>
#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

// API-017 output settings (docs/slices/API-017-output.md): describe, edits through the Output window's
// render-settings command and local history, the desktop's named presets, and `export` request parsing.
namespace vecto_desktop::automation {
using namespace vecto::core;
namespace {
constexpr int kReceiptRefusals = 48;
constexpr std::array kFormats{"png", "jpeg", "exr", "svg", "av1", "tiff", "ffmpeg", "pdf"};
constexpr std::array kSizing{"scale", "exact_width", "exact_height"};
constexpr std::array kExr{"none", "rle", "zip", "zips", "piz", "pxr24", "b44", "b44a", "dwaa", "dwab"};
constexpr std::array kContainers{"webm", "mp4"};
constexpr std::array kPixelSnap{"off", "groups", "objects"};
constexpr std::array kFrameModes{"current", "timeline", "custom"};
constexpr std::array kCollisions{"stop", "rename", "skip", "overwrite"};
constexpr std::array kEditKinds{"set", "undo", "redo", "overwrite_confirmation"};
constexpr std::array kExportKinds{"still", "sequence", "video", "lottie"};

template <std::size_t N>
std::size_t token(const QJsonObject& o, const QString& key, const std::array<const char*, N>& tokens) {
  const auto value = string(o, key, 32);
  for (std::size_t i = 0; i < N; ++i) if (value == tokens[i]) return i;
  throw Error("invalid_request", "Unknown enumeration token");
}
bool present(const QJsonObject& o, const QString& key) { return o.contains(key) && !o.value(key).isNull(); }
bool flag(const QJsonObject& o, const QString& key) {
  if (!o.value(key).isBool()) throw Error("invalid_request", "Expected a Boolean value");
  return o.value(key).toBool();
}
std::int32_t whole(const QJsonObject& o, const QString& key) {
  const auto v = number(o, key);
  if (std::floor(v) != v || v < std::numeric_limits<std::int32_t>::min() || v > std::numeric_limits<std::int32_t>::max())
    throw Error("invalid_request", "Expected a 32-bit integer");
  return static_cast<std::int32_t>(v);
}
std::optional<std::uint32_t> unsigned_field(const QJsonObject& o, const QString& key) {
  if (!present(o, key)) return std::nullopt;
  const auto v = whole(o, key);
  if (v < 0) throw Error("invalid_request", "Expected a non-negative integer");
  return static_cast<std::uint32_t>(v);
}
// Material channel names (procedural-materials.md 11): "all" or a list of names.
std::optional<std::vector<std::string>> channel_names(const QJsonObject& o) {
  if (!present(o, "channels")) return std::nullopt;
  const auto value = o.value("channels");
  if (value.isString() && value.toString() == QStringLiteral("all")) return std::vector<std::string>{};
  const auto items = value.toArray();
  if (!value.isArray() || items.size() > 64) throw Error("invalid_request", "channels is \"all\" or a list of up to 64 names");
  std::vector<std::string> result;
  for (const auto& item : items) {
    if (!item.isString() || item.toString().isEmpty() || item.toString().size() > 256)
      throw Error("invalid_request", "Expected channel names");
    if (std::ranges::find(result, item.toString().toStdString()) == result.end()) result.push_back(item.toString().toStdString());
  }
  return result;
}
std::vector<std::string> ids(const QJsonObject& o, const QString& key) {
  std::vector<std::string> result;
  if (!present(o, key)) return result;
  const auto items = o.value(key).toArray();
  if (!o.value(key).isArray() || items.size() > static_cast<qsizetype>(kOutputArtboards))
    throw Error("limit_exceeded", "Name at most 32 artboards");
  for (const auto& item : items) {
    if (!item.isString() || item.toString().isEmpty() || item.toString().size() > 128) throw Error("invalid_request", "Expected ID strings");
    result.push_back(item.toString().toStdString());
  }
  return result;
}
OutputPresetPatch preset_patch(const QJsonObject& o) {
  OutputPresetPatch patch;
  if (present(o, "format")) patch.format = static_cast<OutputFormat>(token(o, "format", kFormats));
  if (present(o, "scale")) patch.scale = number(o, "scale");
  if (present(o, "sizing")) patch.sizing = static_cast<OutputSizing>(token(o, "sizing", kSizing));
  patch.exact_pixels = unsigned_field(o, "exact_pixels");
  patch.jpeg_quality = unsigned_field(o, "jpeg_quality");
  patch.png_compression_level = unsigned_field(o, "png_compression_level");
  patch.bit_depth = unsigned_field(o, "bit_depth");
  if (present(o, "exr_full_float")) patch.exr_full_float = flag(o, "exr_full_float");
  if (present(o, "exr_compression")) patch.exr_compression = static_cast<ExrCompression>(token(o, "exr_compression", kExr));
  if (present(o, "svg_raster_scale")) patch.svg_raster_scale = number(o, "svg_raster_scale");
  if (present(o, "container")) patch.container = static_cast<Av1Container>(token(o, "container", kContainers));
  if (present(o, "pixel_snap")) patch.pixel_snap = static_cast<PixelSnap>(token(o, "pixel_snap", kPixelSnap));
  if (present(o, "antialiasing")) patch.antialiasing = flag(o, "antialiasing");
  patch.upscale = unsigned_field(o, "upscale");
  if (present(o, "sprite_sheet")) patch.sprite_sheet = flag(o, "sprite_sheet");
  patch.sprite_columns = unsigned_field(o, "sprite_columns");
  patch.sprite_padding = unsigned_field(o, "sprite_padding");
  return patch;
}
OutputRequestPatch request_patch(const QJsonObject& o) {
  OutputRequestPatch patch;
  if (present(o, "frames")) patch.frames = static_cast<RenderFrameMode>(token(o, "frames", kFrameModes));
  if (present(o, "start")) patch.start = whole(o, "start");
  if (present(o, "end")) patch.end = whole(o, "end");
  if (present(o, "step")) patch.step = whole(o, "step");
  if (present(o, "collision")) patch.collision = static_cast<RenderCollision>(token(o, "collision", kCollisions));
  if (present(o, "filename")) patch.filename = string(o, "filename", 180).toStdString();
  patch.channels = channel_names(o);
  return patch;
}
QJsonObject request_json(const RenderRequestSettings& r) {
  QJsonValue channels = QStringLiteral("all");
  if (!r.channels.empty()) {
    QJsonArray names;
    for (const auto& name : r.channels) names.append(text(name));
    channels = names;
  }
  return {{"frames", kFrameModes[static_cast<std::size_t>(r.frames)]}, {"start", static_cast<double>(r.start)},
          {"end", static_cast<double>(r.end)}, {"step", static_cast<double>(r.step)},
          {"filename", text(r.filename)}, {"collision", kCollisions[static_cast<std::size_t>(r.collision)]},
          {"channels", channels}};
}
QJsonValue size_json(const Document& document, const ArtboardIntent& board, const ArtboardRenderValues& values) {
  try {
    auto configured = board;  // the capture's mapping: bleed and resolution included
    set_artboard_render_values(configured, values);
    // A Material board renders its Output Size (procedural-materials.md MAT-013).
    const auto size = vecto::application::resolve_output_size(document, configured, values.output_preset);
    return QJsonObject{{"width", static_cast<double>(size.width)}, {"height", static_cast<double>(size.height)}};
  } catch (const std::exception&) { return QJsonValue(); }
}
QJsonObject setting_json(const Document& document, const ArtboardIntent& board, const RenderSetting& setting) {
  const auto values = render_setting_values(board, setting);
  return {{"id", text(setting.id.text())}, {"name", text(setting.name)}, {"active", !setting.inactive},
          {"batch_selected", setting.batch_selected},
          {"values", QJsonObject{{"width", values.width}, {"height", values.height}, {"fps", values.timeline.fps},
                                 {"start", values.timeline.playback_start}, {"end", values.timeline.playback_end},
                                 {"transparent", values.transparent_background}}},
          {"preset", preset_json(values.output_preset)}, {"request", request_json(setting.request)},
          {"size", size_json(document, board, values)}};
}
QJsonObject refused(QJsonObject result, const std::optional<LifecycleRefusal>& refusal,
                    const std::vector<PropertyTargetRefusal>& targets) {
  result["error"] = QJsonObject{{"code", text(refusal->code)}, {"message", text(refusal->message)}};
  QJsonArray list;
  for (const auto& item : targets) {
    if (list.size() == kReceiptRefusals) break;
    list.append(QJsonObject{{"target", text(item.target)}, {"code", text(item.code)}});
  }
  result["refused"] = list;
  result["refused_count"] = static_cast<int>(targets.size());
  return result;
}
}  // namespace

QJsonObject preset_json(const RasterExportPreset& p) {
  return {{"format", kFormats[static_cast<std::size_t>(p.format)]}, {"extension", text(output_extension(p))},
          {"scale", p.scale}, {"sizing", kSizing[static_cast<std::size_t>(p.sizing)]},
          {"exact_pixels", static_cast<double>(p.exact_pixels)}, {"jpeg_quality", static_cast<double>(p.jpeg_quality)},
          {"png_compression_level", static_cast<double>(p.png_compression_level)},
          {"bit_depth", static_cast<double>(p.bit_depth)}, {"exr_full_float", p.exr_full_float},
          {"exr_compression", kExr[static_cast<std::size_t>(p.exr_compression)]},
          {"svg_raster_scale", p.svg_raster_scale}, {"container", kContainers[static_cast<std::size_t>(p.av1.container)]},
          {"pixel_snap", kPixelSnap[static_cast<std::size_t>(p.pixel_snap)]}, {"antialiasing", p.antialiasing},
          {"upscale", static_cast<double>(p.upscale)}, {"sprite_sheet", p.sprite_sheet},
          {"sprite_columns", static_cast<double>(p.sprite_columns)},
          {"sprite_padding", static_cast<double>(p.sprite_padding)}};
}

QJsonObject describe_output(EditorServices& editor, const QJsonObject& params) {
  const auto targets = ids(params, "artboards");
  const auto native = editor.automation.describe_output(targets);
  QJsonObject result{{"state", state(native.state)}};
  if (native.refusal) return refused(result, native.refusal, native.refused);
  QJsonArray boards;
  for (const auto* board : native.artboards) {
    QJsonArray settings;
    for (const auto& setting : board->render_settings) settings.append(setting_json(editor.session.document(), *board, setting));
    const auto* active = active_render_setting(*board);
    // The Material channels a render can write (procedural-materials.md 11); empty without a Material.
    QJsonArray channels;
    for (const auto& channel : vecto::application::artboard_output_channels(editor.session.document(), board->id))
      channels.append(QJsonObject{{"name", text(channel.name)},
                                  {"interpretation", channel.rgb ? "data_rgb" : channel.data ? "data" : "color"}});
    boards.append(QJsonObject{{"id", text(board->id.text())}, {"name", text(board->name)}, {"width", board->width},
        {"height", board->height}, {"transparent", board->transparent_background},
        {"active_setting", active ? QJsonValue(text(active->id.text())) : QJsonValue()}, {"settings", settings},
        {"channels", channels}});
  }
  QJsonArray presets;
  for (const auto& preset : vecto::ui::windows::load_output_presets()) {
    RenderRequestSettings request;
    request.frames = static_cast<RenderFrameMode>(preset.range_mode);
    request.start = preset.range.start; request.end = preset.range.end; request.step = preset.range.step;
    request.collision = static_cast<RenderCollision>(preset.collision);
    request.filename = preset.filename.toStdString();
    presets.append(QJsonObject{{"name", preset.name}, {"builtin", preset.builtin}, {"preset", preset_json(preset.output)},
                               {"request", request_json(request)}});
  }
  QJsonArray formats;
  for (const auto* name : kFormats) formats.append(name);
  result["artboards"] = boards;
  result["history"] = QJsonObject{{"undo", static_cast<double>(native.history_undo)}, {"redo", static_cast<double>(native.history_redo)},
                                  {"stack", "render_settings"}};
  result["presets"] = presets;
  result["formats"] = formats;
  result["overwrite_sequences_without_asking"] = editor.session.document_open() &&
      editor.session.document().overwrite_sequences_without_asking();
  return result;
}

QJsonObject output_edit(const QJsonObject& params, EditorServices& editor) {
  OutputEditRequest request;
  request.kind = static_cast<OutputEditKind>(token(params, "kind", kEditKinds));
  if (request.kind == OutputEditKind::set) {
    request.artboards = ids(params, "artboards");
    if (present(params, "setting")) request.setting = string(params, "setting").toStdString();
    if (present(params, "preset")) {
      const auto name = string(params, "preset", 240);
      const auto presets = vecto::ui::windows::load_output_presets();
      const auto found = std::ranges::find_if(presets, [&](const auto& p) { return p.name == name; });
      if (found == presets.end()) {
        const auto current = editor.automation.state();
        return QJsonObject{{"state", state(current)}, {"error", QJsonObject{{"code", "not_found"}, {"message", "No named output preset has this name"}}}};
      }
      request.preset = found->output;
      OutputRequestPatch preset_request;
      preset_request.frames = static_cast<RenderFrameMode>(found->range_mode);
      preset_request.start = found->range.start; preset_request.end = found->range.end; preset_request.step = found->range.step;
      preset_request.collision = static_cast<RenderCollision>(found->collision);
      preset_request.filename = found->filename.toStdString();
      request.preset_request = preset_request;
    }
    request.output = preset_patch(params);
    request.request = request_patch(params);
  }
  if (request.kind == OutputEditKind::overwrite_confirmation) request.overwrite_without_asking = flag(params, "value");
  const auto native = editor.automation.edit_output(state(object(params, "expected"), editor.automation.state()), request);
  QJsonObject result{{"state", state(native.state)}, {"dirty", editor.session.dirty()}};
  if (native.refusal) return refused(result, native.refusal, native.refused);
  QJsonArray changed;
  for (const auto& id : native.changed) changed.append(text(id.text()));
  result["status"] = "committed"; result["committed"] = true;
  result["kind"] = kEditKinds[static_cast<std::size_t>(request.kind)];
  result["changed"] = changed;
  result["message"] = text(native.message);
  const bool document_history = request.kind == OutputEditKind::overwrite_confirmation;
  result["history"] = QJsonObject{{"recorded", native.history_recorded},
      {"stack", document_history ? "document" : "render_settings"},
      {"undo", static_cast<double>(editor.artboards.render_settings_undo_size())},
      {"redo", static_cast<double>(editor.artboards.render_settings_redo_size())}};
  return result;
}

OutputExportRequest export_request(const QJsonObject& params) {
  OutputExportRequest request;
  request.kind = static_cast<OutputExportKind>(token(params, "kind", kExportKinds));
  request.artboard = string(params, "artboard").toStdString();
  if (present(params, "setting")) request.setting = string(params, "setting").toStdString();
  request.path = std::filesystem::path(string(params, "path", 4096).toStdU16String());
  if (present(params, "frame")) request.frame = whole(params, "frame");
  if (present(params, "start")) request.start = whole(params, "start");
  if (present(params, "end")) request.end = whole(params, "end");
  if (present(params, "step")) request.step = whole(params, "step");
  request.overwrite = present(params, "overwrite") && flag(params, "overwrite");
  request.output = preset_patch(params);
  request.channels = channel_names(params);
  return request;
}
}  // namespace vecto_desktop::automation
