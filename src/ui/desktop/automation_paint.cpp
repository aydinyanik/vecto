#include "automation_paint.hpp"
#include "automation_hierarchy.hpp"
#include "automation_protocol.hpp"
#include "../../renderer/skia_paint_backdrop.hpp"
#include "../../renderer/skia_paint_mix_gpu.hpp"
#include "../../renderer/skia_selection_matte.hpp"
#include "../windows/object_context_menu.hpp"
#include "vecto/core/automation_paint.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include <QtCore/QJsonArray>
#include <algorithm>
#include <array>
#include <cmath>

namespace vecto_desktop::automation {
using namespace vecto::core;
namespace {
// Receipts stay within the 16 KiB per-record retention reservation.
constexpr int kReceiptIds = 64, kReceiptRefusals = 48;
constexpr std::array kKinds{"stroke", "fill", "select", "delete_pixels", "fill_reference", "clear", "layer_settings",
                            "live_fill", "expand", "rasterize_images", "rasterize", "apply_scale", "trim",
                            "liquify_snapshot", "liquify_snapshot_clear", "fill_new_layer", "copy_pixels", "cut_pixels",
                            "paste_pixels", "merge_layers"};
constexpr std::array kTrimBounds{"artboard", "bleed"};
constexpr std::array kMaskKinds{"create", "add", "source_visible", "place", "make_unique", "pick_matte"};
constexpr std::array kMattePicks{"replace", "add", "remove"};
constexpr std::array kSpaces{"world", "artboard"};
constexpr std::array kStrokeModes{"paint", "erase", "clone", "liquify", "heal"};
constexpr std::array kHealTypes{"content_aware", "proximity_match", "create_texture"};
constexpr std::array kHealBlends{"normal", "replace", "multiply", "screen", "darken", "lighten", "color", "luminosity"};
constexpr std::array kLiquifyTools{"forward_warp", "reconstruct", "twirl", "pucker", "bloat", "push_left"};
constexpr int kLiquifyHoldDabs = 600;
constexpr std::array kSamples{"current", "all", "references"};
constexpr std::array kExpand{"line_center", "pixels"};
constexpr std::array kFillTargets{"any", "unpainted", "painted"};
constexpr std::array kSelectOps{"all", "none", "reselect", "invert", "shape", "load", "object", "subject", "quick", "magnetic",
                                "grow", "shrink", "feather", "smooth", "border", "refine_edge", "color", "field", "path", "save", "load_saved", "delete_saved"};
constexpr std::array kColorRanges{"sampled", "highlights", "midtones", "shadows", "skin"};
constexpr std::array kRefineOutputs{"selection", "paint_layer", "mask", "paint_field"};
constexpr std::array kShapes{"rectangle", "ellipse", "polygon"};
constexpr std::array kCombine{"replace", "add", "subtract", "intersect"};
constexpr std::array kFormats{"rgba8", "rgba16f"};
constexpr std::array kResampling{"nearest", "bilinear", "bicubic", "catmull-rom", "lanczos"};
constexpr std::array kPlacement{"move", "copy", "link"};

template <std::size_t N>
std::size_t token(const QJsonObject& o, const QString& key, const std::array<const char*, N>& tokens, std::size_t fallback) {
  if (!o.contains(key) || o.value(key).isNull()) return fallback;
  const auto value = string(o, key);
  for (std::size_t i = 0; i < N; ++i) if (value == tokens[i]) return i;
  throw Error("invalid_request", "Unknown enumeration token");
}
template <std::size_t N>
std::size_t required(const QJsonObject& o, const QString& key, const std::array<const char*, N>& tokens) {
  const auto index = token(o, key, tokens, N);
  if (index == N) throw Error("invalid_request", "A required kind or op token is missing");
  return index;
}
bool present(const QJsonObject& o, const QString& key) { return o.contains(key) && !o.value(key).isNull(); }
bool boolean(const QJsonObject& o, const QString& key, bool fallback) {
  if (!present(o, key)) return fallback;
  if (!o.value(key).isBool()) throw Error("invalid_request", "Expected a boolean");
  return o.value(key).toBool();
}
double number_or(const QJsonObject& o, const QString& key, double fallback) { return present(o, key) ? number(o, key) : fallback; }
QJsonArray array(const QJsonObject& o, const QString& key, std::size_t limit, bool required = true) {
  if (!present(o, key) && !required) return {};
  if (!o.value(key).isArray()) throw Error("invalid_request", "Expected an array");
  const auto items = o.value(key).toArray();
  if (items.size() > static_cast<qsizetype>(limit)) throw Error("limit_exceeded", "Too many entries");
  return items;
}
QJsonObject entry(const QJsonValue& value) {
  if (!value.isObject()) throw Error("invalid_request", "Expected an array of objects");
  return value.toObject();
}
std::vector<std::string> strings(const QJsonObject& o, const QString& key, std::size_t limit, bool required = true) {
  std::vector<std::string> result;
  for (const auto& item : array(o, key, limit, required)) {
    if (!item.isString() || item.toString().isEmpty() || item.toString().toUtf8().size() > 128)
      throw Error("invalid_request", "Every entry must be a bounded nonempty string");
    result.push_back(item.toString().toStdString());
  }
  return result;
}
std::string id_text(const QJsonObject& o, const QString& key) { return present(o, key) ? string(o, key).toStdString() : std::string{}; }
Point point_of(const QJsonValue& value) {
  const auto o = entry(value);
  return {number(o, "x"), number(o, "y")};
}
Color color_of(const QJsonObject& o, const QString& key, Color fallback) {
  if (!present(o, key)) return fallback;
  const auto color = object(o, key);
  const auto rgba = color.value("rgba").toArray();
  if (string(color, "encoding") != "srgb" || rgba.size() != 4)
    throw Error("invalid_request", "color is {encoding: srgb, rgba: [r, g, b, a]}");
  for (const auto& c : rgba)
    if (!c.isDouble()) throw Error("invalid_request", "Color components are numbers");
  return Color{rgba[0].toDouble(), rgba[1].toDouble(), rgba[2].toDouble(), rgba[3].toDouble()};
}
QJsonObject color_json(const Color& color) {
  const auto c = color_in_space(color, ColorSpace::srgb);
  return {{"encoding", "srgb"}, {"rgba", QJsonArray{c.red, c.green, c.blue, c.alpha}}};
}
QJsonValue id_or_null(const std::optional<Uuid>& id) { return id ? QJsonValue(text(id->text())) : QJsonValue(); }
QJsonValue rect(const std::optional<PixelRect>& r) {
  if (!r || r->empty()) return QJsonValue();
  return QJsonObject{{"x", r->x}, {"y", r->y}, {"width", r->width}, {"height", r->height}};
}
QJsonArray ids(const std::vector<Uuid>& values) {
  QJsonArray result;
  for (const auto& id : values)
    if (result.size() < kReceiptIds) result.append(text(id.text()));
  return result;
}
template <typename Native>
QJsonObject refused(QJsonObject result, const Native& native) {
  result["error"] = QJsonObject{{"code", text(native.refusal->code)}, {"message", text(native.refusal->message)}};
  QJsonArray refused;
  for (const auto& item : native.refused) {
    if (refused.size() == kReceiptRefusals) break;
    refused.append(QJsonObject{{"target", text(item.target)}, {"code", text(item.code)}});
  }
  result["refused"] = refused;
  result["refused_count"] = static_cast<int>(native.refused.size());
  return result;
}
StrokeSample sample_of(const QJsonObject& o) {
  StrokeSample sample;
  sample.position = {number(o, "x"), number(o, "y")};
  if (present(o, "pressure")) sample.pressure = number(o, "pressure");
  sample.tilt_x = number_or(o, "tilt_x", 0.0);
  sample.tilt_y = number_or(o, "tilt_y", 0.0);
  sample.roll = number_or(o, "roll", 0.0);
  if (present(o, "time")) sample.time = number(o, "time");
  return sample;
}
// API-012's brush spec: a built-in preset by name, then Stroke width and brush-setting overrides.
StrokeBrushSpec preset_of(const QJsonObject& o) {
  StrokeBrushSpec spec;
  spec.preset = string(o, "preset").toStdString();
  if (present(o, "width")) spec.width = number(o, "width");
  if (!present(o, "settings")) return spec;
  if (!o.value("settings").isObject()) throw Error("invalid_request", "settings is an object of brush settings");
  const auto settings = o.value("settings").toObject();
  if (settings.size() > static_cast<qsizetype>(kStrokeSettings)) throw Error("limit_exceeded", "At most 32 brush settings");
  for (auto it = settings.begin(); it != settings.end(); ++it) {
    const auto& item = it.value();
    AnimationValue value;
    if (item.isBool()) value = item.toBool();
    else if (item.isDouble() && std::isfinite(item.toDouble())) value = item.toDouble();
    else if (item.isString() && item.toString().toUtf8().size() <= 64) value = item.toString().toStdString();
    else throw Error("invalid_request", "Brush settings are numbers, Booleans or mode names");
    spec.settings.emplace_back(it.key().toStdString(), std::move(value));
  }
  return spec;
}
PaintBrushSpec brush_of(const QJsonObject& params) {
  PaintBrushSpec brush;
  if (!present(params, "brush")) return brush;
  const auto o = object(params, "brush");
  brush.radius = number_or(o, "radius", brush.radius);
  brush.hardness = number_or(o, "hardness", brush.hardness);
  brush.flow = number_or(o, "flow", brush.flow);
  brush.opacity = number_or(o, "opacity", brush.opacity);
  brush.color = color_of(o, "color", brush.color);
  brush.aliased = boolean(o, "aliased", false);
  brush.pressure_size = boolean(o, "pressure_size", false);
  brush.pressure_strength = boolean(o, "pressure_strength", false);
  if (present(o, "preset")) brush.preset = preset_of(object(o, "preset"));
  return brush;
}
QJsonObject describe_one(const PaintDescription& d) {
  QJsonObject item{{"id", text(d.id.text())}, {"fill_reference", d.fill_reference}};
  switch (d.kind) {
    case PaintTargetKind::paint_layer:
      item["kind"] = "paint_layer";
      item["format"] = kFormats[static_cast<std::size_t>(d.format)];
      item["density"] = d.density;
      item["resampling"] = text(paint_resampling_name(d.resampling));
      item["indexed"] = d.indexed;
      item["seamless"] = d.seamless;
      item["tiles"] = static_cast<qint64>(d.tiles);
      item["pixel_bounds"] = rect(d.pixel_bounds);
      item["liquify_snapshot"] = d.liquify_snapshot;
      item["drawing"] = d.lines ? QJsonValue(QJsonObject{{"lines", id_or_null(d.lines)}, {"areas", id_or_null(d.areas)}}) : QJsonValue();
      item["pixel_selection"] = d.selection_bounds
          ? QJsonValue(QJsonObject{{"active", d.selection_active}, {"bounds", rect(d.selection_bounds)}}) : QJsonValue();
      break;
    case PaintTargetKind::live_paint: {
      item["kind"] = "live_paint";
      item["gap"] = d.gap;
      item["expand"] = d.expand;
      QJsonArray fills;
      for (const auto& fill : d.fills) fills.append(QJsonObject{{"id", text(fill.id.text())}, {"color", color_json(fill.color)}});
      item["fills"] = fills;
      item["fill_count"] = static_cast<qint64>(d.fill_count);
      break;
    }
    case PaintTargetKind::mask:
      item["kind"] = "mask";
      item["parent"] = id_or_null(d.parent);
      item["source"] = id_or_null(d.source);
      item["component"] = id_or_null(d.component);
      item["link"] = id_or_null(d.link);
      item["follow"] = text(d.follow);
      item["source_visible"] = d.source_visible ? QJsonValue(*d.source_visible) : QJsonValue();
      item["settings"] = QJsonObject{{"operation", text(mask_enum_name(d.mask.operation))},
                                     {"interpretation", text(mask_enum_name(d.mask.interpretation))},
                                     {"stage", text(mask_enum_name(d.mask.stage))},
                                     {"invert", d.mask.invert}, {"strength", d.mask.strength}, {"feather", d.mask.feather}};
      {
        QJsonArray mattes;
        for (const auto& name : d.mattes) mattes.append(text(name));
        item["mattes"] = mattes;
        if (d.cryptomatte_layer.empty()) {
          item["cryptomatte"] = QJsonValue();
        } else {
          QJsonArray objects;
          for (const auto& name : d.cryptomatte_objects) objects.append(text(name));
          item["cryptomatte"] = QJsonObject{{"layer", text(d.cryptomatte_layer)}, {"objects", objects},
                                            {"object_count", static_cast<qint64>(d.cryptomatte_object_count)}};
        }
      }
      break;
    case PaintTargetKind::other: item["kind"] = "other"; break;
  }
  return item;
}
PaintEditRequest paint_request(const QJsonObject& params) {
  PaintEditRequest request;
  request.kind = static_cast<PaintEditKind>(required(params, "kind", kKinds));
  request.space = static_cast<StrokeSpace>(token(params, "space", kSpaces, 0));
  request.layer = id_text(params, "layer");
  switch (request.kind) {
    case PaintEditKind::stroke:
      for (const auto& item : array(params, "samples", kPaintSamples)) request.samples.push_back(sample_of(entry(item)));
      request.mode = std::array{PaintStrokeMode::paint, PaintStrokeMode::erase, PaintStrokeMode::clone,
                                PaintStrokeMode::liquify, PaintStrokeMode::heal}[token(params, "mode", kStrokeModes, 0)];
      request.heal.type = static_cast<PaintHealType>(token(params, "heal_type", kHealTypes, 0));
      request.heal.blend = static_cast<PaintHealBlend>(token(params, "heal_blend", kHealBlends, 0));
      request.heal.diffusion = int(std::clamp(number_or(params, "heal_diffusion", 5.0), double(kPaintHealDiffusionMinimum), double(kPaintHealDiffusionMaximum)));
      request.heal.variation = static_cast<std::uint32_t>(std::clamp(number_or(params, "heal_variation", 0.0), 0.0, 65535.0));
      request.liquify_tool = static_cast<PaintLiquifyTool>(token(params, "liquify_tool", kLiquifyTools, 0));
      request.liquify_reverse = boolean(params, "liquify_reverse", false);
      request.liquify_hold = int(std::clamp(number_or(params, "liquify_hold", 0.0), 0.0, double(kLiquifyHoldDabs)));
      if (params.contains("clone_source")) request.clone_source = point_of(params.value("clone_source"));
      request.sample_all_layers = boolean(params, "sample_all_layers", false);
      request.brush = brush_of(params);
      break;
    case PaintEditKind::fill:
      request.point = point_of(params.value("point"));
      request.color = color_of(params, "color", request.color);
      request.opacity = number_or(params, "opacity", 1.0);
      request.fill.tolerance = number_or(params, "tolerance", request.fill.tolerance);
      request.fill.contiguous = boolean(params, "contiguous", true);
      request.fill.gap = number_or(params, "gap", 0.0);
      request.fill.expand = static_cast<PaintFillExpand>(token(params, "expand", kExpand, 0));
      request.fill.expand_pixels = number_or(params, "expand_pixels", request.fill.expand_pixels);
      request.fill_target = static_cast<PaintFillTarget>(token(params, "target", kFillTargets, 0));
      request.sample = static_cast<PaintFillSampleMode>(token(params, "sample", kSamples, 0));
      break;
    case PaintEditKind::select:
      request.select = static_cast<PaintSelectOp>(required(params, "op", kSelectOps));
      request.shape = std::array{PixelSelectionShape::rectangle, PixelSelectionShape::ellipse,
                                 PixelSelectionShape::polygon}[token(params, "shape", kShapes, 0)];
      for (const auto& item : array(params, "points", kPaintSelectionPoints, false)) request.points.push_back(point_of(item));
      for (const auto& item : array(params, "exclude", kPaintSelectionPoints, false)) request.exclude.push_back(point_of(item));
      if (present(params, "box")) {
        const auto corners = array(params, "box", 2, true);
        if (corners.size() != 2) throw Error("invalid_request", "box takes two corner points");
        request.box = std::array{point_of(corners[0]), point_of(corners[1])};
      }
      request.diameter = number_or(params, "diameter", request.diameter);
      request.width = number_or(params, "width", request.width);
      request.radius = number_or(params, "radius", request.radius);
      request.refine.radius = number_or(params, "edge_radius", request.refine.radius);
      request.refine.smart_radius = boolean(params, "smart_radius", false);
      request.refine.smooth = number_or(params, "smooth", 0.0);
      request.refine.feather = number_or(params, "feather", 0.0);
      request.refine.contrast = number_or(params, "contrast", 0.0);
      request.refine.shift_edge = number_or(params, "shift_edge", 0.0);
      request.refine.decontaminate = number_or(params, "decontaminate", 0.0);
      request.refine_output = static_cast<RefineEdgeOutput>(token(params, "output", kRefineOutputs, 0));
      request.combine = static_cast<PixelSelectionCombine>(token(params, "combine", kCombine, 0));
      request.antialias = boolean(params, "antialias", true);
      request.invert = boolean(params, "invert", false);
      request.source = id_text(params, "source");
      request.name = id_text(params, "name");
      request.sample = static_cast<PaintFillSampleMode>(token(params, "sample", kSamples, 0));
      request.color_match.tolerance = number_or(params, "tolerance", request.color_match.tolerance);
      request.color_match.falloff = number_or(params, "falloff", 0.0);
      request.color_match.contiguous = boolean(params, "contiguous", true);
      request.color_match.range = static_cast<PixelColorRange>(token(params, "range", kColorRanges, 0));
      request.path_tolerance = number_or(params, "path_tolerance", request.path_tolerance);
      break;
    case PaintEditKind::delete_pixels:
    case PaintEditKind::copy_pixels:
    case PaintEditKind::cut_pixels:
    case PaintEditKind::paste_pixels: break;
    case PaintEditKind::fill_reference:
      request.targets = strings(params, "targets", kPaintTargets);
      request.value = boolean(params, "value", true);
      break;
    case PaintEditKind::clear:
    case PaintEditKind::liquify_snapshot:
    case PaintEditKind::liquify_snapshot_clear:
    case PaintEditKind::expand:
    case PaintEditKind::rasterize_images:
    case PaintEditKind::merge_layers:
    case PaintEditKind::apply_scale: request.targets = strings(params, "targets", kPaintTargets); break;
    case PaintEditKind::trim:  // Edit › Trim: named targets, or `all`, to the artboard or bleed edge
      request.all = boolean(params, "all", false);
      if (present(params, "targets")) request.targets = strings(params, "targets", kPaintTargets);
      request.trim_bounds = static_cast<TrimBounds>(token(params, "to", kTrimBounds, 0));
      break;
    case PaintEditKind::rasterize:  // API-043: Rasterize, or Rasterize Copy with keep_source
      request.targets = strings(params, "targets", kPaintTargets);
      request.keep_source = boolean(params, "keep_source", false);
      break;
    case PaintEditKind::layer_settings:
      request.targets = strings(params, "targets", kPaintTargets);
      if (present(params, "format")) request.format = static_cast<PaintPixelFormat>(token(params, "format", kFormats, 0));
      if (present(params, "resampling"))
        request.resampling = static_cast<PaintResampling>(token(params, "resampling", kResampling, 0));
      if (present(params, "density")) request.density = number(params, "density");
      break;
    case PaintEditKind::live_fill:
      request.point = point_of(params.value("point"));
      request.color = color_of(params, "color", request.color);
      request.group = id_text(params, "group");
      request.gap = number_or(params, "gap", 8.0);
      request.clear = boolean(params, "clear", false);
      break;
    case PaintEditKind::fill_new_layer:
      request.point = point_of(params.value("point"));
      request.color = color_of(params, "color", request.color);
      request.opacity = number_or(params, "opacity", 1.0);
      break;
  }
  return request;
}
QJsonObject edit_result(const PaintEditReceipt& native, EditorServices& editor, const QString& kind) {
  QJsonObject result{{"state", state(native.state)}, {"dirty", editor.session.dirty()}};
  if (native.refusal) return refused(result, native);
  result["status"] = "committed"; result["committed"] = true;
  result["kind"] = kind;
  result["created"] = ids(native.created);
  result["created_count"] = static_cast<int>(native.created.size());
  result["selection"] = ids(native.selection);
  result["selection_count"] = static_cast<int>(native.selection.size());
  result["layer"] = id_or_null(native.layer);
  if (kind == QStringLiteral("trim")) {
    result["trimmed"] = ids(native.trimmed);
    result["trimmed_count"] = static_cast<int>(native.trimmed.size());
    QJsonArray skipped;
    for (const auto& item : native.skipped)
      if (skipped.size() < kReceiptRefusals) skipped.append(QJsonObject{{"target", text(item.target)}, {"code", text(item.code)}});
    result["skipped"] = skipped;
    result["skipped_count"] = static_cast<int>(native.skipped.size());
  }
  result["message"] = text(native.message);
  result["history"] = QJsonObject{{"recorded", native.history_recorded},
      {"label", native.history_recorded ? QJsonValue(text(native.label)) : QJsonValue()}, {"stack", "document_undo"}};
  return result;
}
}  // namespace

PaintEditRequest paint_edit_request(const QJsonObject& params) { return paint_request(params); }

PaintSampler paint_sampler() {
  // Fill sampling of rendered sources: the Final renderer's CPU tiles on the layer's pixel grid (the canvas's).
  // Rasterize Image and Sample All Layers: the Final output renderer the desktop window installs.
  return {[](std::shared_ptr<const EvaluatedScene> scene, std::size_t count, AffineTransform to_pixel,
             std::function<bool(const DrawItem&)> keep) {
            return vecto::renderer::paint_sample_renderer(std::move(scene), count, to_pixel, std::move(keep));
          },
          vecto::ui::windows::installed_branch_rasterizer(), vecto::renderer::paint_mix_gpu(),
          vecto::renderer::refine_edge_matte_solver()};
}

QJsonObject describe_paint(EditorServices& editor, const QJsonObject& params) {
  const auto native = editor.automation.describe_paint(strings(params, "targets", kPaintTargets));
  QJsonObject result{{"state", state(native.state)}, {"consistency", "authored_base_values"}};
  if (native.refusal) return refused(result, native);
  QJsonArray targets;
  for (const auto& d : native.targets) targets.append(describe_one(d));
  result["targets"] = targets;
  QJsonArray saved;
  for (const auto& [id, name] : native.saved_selections)
    saved.append(QJsonObject{{"id", QString::fromStdString(id.text())}, {"name", QString::fromStdString(name)}});
  result["saved_selections"] = saved;
  return result;
}

bool paint_method(const QString& method) { return method == "paint_create" || method == "paint_edit" || method == "mask_edit"; }

QJsonObject paint_mutation(const QString& method, const QJsonObject& params, EditorServices& editor) {
  const auto expected = state(object(params, "expected"), editor.automation.state());
  if (method == "paint_create")
    return hierarchy_receipt(editor.automation.create_paint_layer(expected, creation_context(params, 0)), editor);
  if (method == "mask_edit") {
    MaskEditRequest request;
    request.kind = static_cast<MaskEditKind>(required(params, "kind", kMaskKinds));
    request.targets = strings(params, "targets", kPaintTargets);
    request.component = id_text(params, "component");
    request.visible = boolean(params, "visible", true);
    request.parent = id_text(params, "parent");
    if (present(params, "index")) {
      const auto index = number(params, "index");
      if (index < 0 || index > 1e6 || std::floor(index) != index) throw Error("invalid_request", "index is a nonnegative integer");
      request.index = static_cast<std::size_t>(index);
    }
    request.mode = static_cast<MaskPlacementMode>(token(params, "mode", kPlacement, 0));
    if (request.kind == MaskEditKind::pick_matte) {
      request.matte = id_text(params, "matte");
      if (present(params, "point")) request.point = point_of(params.value("point"));
      request.pick = static_cast<MaskCommands::MattePick>(token(params, "pick", kMattePicks, 0));
    }
    return edit_result(editor.automation.edit_masks(expected, request), editor, kMaskKinds[static_cast<std::size_t>(request.kind)]);
  }
  const auto request = paint_request(params);
  const auto sampler = paint_sampler();
  return edit_result(editor.automation.edit_paint(expected, request, &sampler), editor,
                     kKinds[static_cast<std::size_t>(request.kind)]);
}
}  // namespace vecto_desktop::automation
