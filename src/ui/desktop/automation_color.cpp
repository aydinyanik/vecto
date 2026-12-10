#include "automation_color.hpp"
#include "automation_protocol.hpp"
#include "../../renderer/compositing_precision_support.hpp"
#include "../windows/artboard_settings_fields.hpp"
#include "../windows/document_cmyk_profile_control.hpp"
#include "../windows/proof_preview_menu.hpp"
#include "vecto/color/cmyk_converter.hpp"
#include "vecto/core/automation_color.hpp"
#include "vecto/core/cmyk_conversion.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include <QtCore/QJsonArray>
#include <array>
#include <filesystem>
#include <stdexcept>

// API-040 (docs/slices/API-040-color-management.md): the document's color settings and per-object Precision.
namespace vecto_desktop::automation {
using namespace vecto::core;
namespace {
constexpr int kReceiptRefusals = 48;
constexpr std::array kKinds{"profile", "cmyk_profile", "proof_setup", "blend_mode_space", "compositing_precision",
                            "rendering_space", "object_precision", "artboard_output"};
constexpr std::array kChanges{"editing", "assign", "convert"};
// The persisted proof intent tokens (serialization_icc_profiles_*.inc).
constexpr std::array kProofIntents{"perceptual", "relative_colorimetric", "saturation", "absolute_colorimetric"};
constexpr std::array kRenderingSpaces{RenderingSpace::acescg, RenderingSpace::linear_rec2020};

bool present(const QJsonObject& o, const QString& key) { return o.contains(key) && !o.value(key).isNull(); }
template <std::size_t N>
std::size_t token(const QJsonObject& o, const QString& key, const std::array<const char*, N>& tokens) {
  const auto value = string(o, key, 32);
  for (std::size_t i = 0; i < N; ++i) if (value == tokens[i]) return i;
  throw Error("invalid_request", ("Unknown token for " + key.toStdString()).c_str());
}
template <typename T>
T parsed(const QJsonObject& o, const QString& key, std::optional<T> (*parse)(std::string_view) noexcept) {
  const auto value = string(o, key, 32).toStdString();
  if (const auto found = parse(value)) return *found;
  throw Error("invalid_request", ("Unknown token for " + key.toStdString()).c_str());
}
bool flag(const QJsonObject& o, const QString& key) {
  if (!o.value(key).isBool()) throw Error("invalid_request", (key.toStdString() + " is a Boolean").c_str());
  return o.value(key).toBool();
}
std::vector<std::string> ids(const QJsonObject& o, const QString& key) {
  if (!present(o, key)) return {};
  if (!o.value(key).isArray()) throw Error("invalid_request", "Expected an array of IDs");
  const auto items = o.value(key).toArray();
  if (items.size() > static_cast<qsizetype>(kColorTargets)) throw Error("limit_exceeded", "Name at most 256 IDs");
  std::vector<std::string> result;
  for (const auto& item : items) {
    if (!item.isString() || item.toString().isEmpty() || item.toString().toUtf8().size() > 128)
      throw Error("invalid_request", "Every ID must be a bounded nonempty string");
    result.push_back(item.toString().toStdString());
  }
  return result;
}
QJsonObject with_refusal(QJsonObject result, const LifecycleRefusal& refusal, const std::vector<PropertyTargetRefusal>& targets) {
  result["error"] = QJsonObject{{"code", text(refusal.code)}, {"message", text(refusal.message)}};
  QJsonArray items;
  for (const auto& item : targets) {
    if (items.size() == kReceiptRefusals) break;
    items.append(QJsonObject{{"target", text(item.target)}, {"code", text(item.code)}});
  }
  result["refused"] = items;
  result["refused_count"] = static_cast<int>(targets.size());
  return result;
}
QJsonValue icc_json(const IccProfileRef& profile) {
  if (!profile) return QJsonValue::Null;
  return QJsonObject{{"sha256", text(profile->sha256)}, {"description", text(profile->description)},
                     {"resolved", !profile->bytes.empty()}, {"bytes", static_cast<double>(profile->bytes.size())}};
}
QString precision_token(std::optional<CompositingPrecision> value) {
  return value ? text(compositing_precision_name(*value)) : QStringLiteral("inherit");
}
template <typename Range, typename Name, typename Label>
QJsonArray choices(const Range& values, Name name, Label label) {
  QJsonArray result;
  for (const auto value : values) result.append(QJsonObject{{"token", text(name(value))}, {"label", text(label(value))}});
  return result;
}
QJsonObject choice_lists() {
  QJsonArray changes, intents, object_precisions{"inherit"};
  for (const auto* change : kChanges) changes.append(change);
  for (const auto* intent : kProofIntents) intents.append(intent);
  for (const auto value : kCompositingPrecisions) object_precisions.append(text(compositing_precision_name(value)));
  return {{"profiles", choices(kColorProfiles, color_profile_name, color_profile_label)},
          {"profile_changes", changes}, {"cmyk_changes", QJsonArray{"assign", "convert"}}, {"proof_intents", intents},
          {"blend_mode_spaces", choices(kBlendModeSpaces, blend_mode_space_name, blend_mode_space_label)},
          {"compositing_precisions", choices(kCompositingPrecisions, compositing_precision_name, compositing_precision_label)},
          {"object_precisions", object_precisions},
          {"rendering_spaces", choices(kRenderingSpaces, rendering_space_name, [](RenderingSpace space) {
             return std::string_view(space == RenderingSpace::acescg ? "ACEScg" : "Linear Rec.2020");
           })}};
}

// An ICC file read exactly as the desktop's chooser reads it (bytes, never the path). Refusals carry no side effect.
struct IccFile final {
  IccProfileRef profile;
  std::optional<LifecycleRefusal> refusal;
};
enum class IccUse { proof, cmyk, output };
IccFile icc_file(const QJsonObject& o, const QString& key, IccUse use) {
  if (!present(o, key)) return {};
  const auto path = string(o, key, 4096);
  const std::filesystem::path native(path.toStdU16String());
  if (path.isEmpty() || !native.is_absolute()) return {{}, LifecycleRefusal{"invalid_path", "The ICC path is absolute"}};
  std::error_code error;
  if (!std::filesystem::is_regular_file(native, error)) return {{}, LifecycleRefusal{"not_found", "No ICC file at this path"}};
  try {
    namespace windows = vecto::ui::windows;
    return {use == IccUse::cmyk ? windows::cmyk_icc_resource(path) : use == IccUse::proof ? windows::proof_icc_resource(path)
                                                                 : windows::output_icc_resource(native), {}};
  } catch (const std::exception& failure) {
    return {{}, LifecycleRefusal{"unsupported_profile", failure.what()}};
  }
}
// The desktop prepares a CMYK converter behind a modal progress dialog when the UI thread first needs one. An
// automation edit must not open a nested event loop, so the converters it needs are compiled and registered first.
void prepare_cmyk(const IccProfileRef& profile) {
  if (!profile || profile->bytes.empty() || find_cmyk_converter(profile->sha256)) return;
  if (auto converter = vecto::color::make_cmyk_converter_factory()(*profile.resource))
    register_cmyk_converter(profile->sha256, std::move(converter));
}
}  // namespace

QJsonObject describe_color(EditorServices& editor, const QJsonObject& params) {
  const auto targets = ids(params, "targets");
  const auto native = editor.automation.describe_color(targets);
  QJsonObject result{{"state", state(native.state)}};
  if (native.refusal) return with_refusal(result, *native.refusal, native.refused);
  const auto float_supported = vecto::renderer::canvas_full_precision();
  QJsonArray objects, overrides;
  for (const auto& item : native.objects)
    objects.append(QJsonObject{{"id", text(item.id)}, {"precision", precision_token(item.precision)},
                               {"effective", text(compositing_precision_name(item.effective))}});
  for (const auto& id : native.overrides) overrides.append(text(id));
  const auto& proof = native.proof;
  result["profile"] = text(color_profile_name(native.profile));
  result["working_space"] = text(native.intent.working_space);
  result["cmyk_profile"] = icc_json(native.cmyk_profile);
  result["proof"] = QJsonObject{{"profile", icc_json(proof.profile)},
      {"intent", kProofIntents[static_cast<std::size_t>(proof.intent)]},
      {"simulate_paper", proof.simulate_paper}, {"simulate_ink", proof.simulate_ink}};
  result["blend_mode_space"] = text(blend_mode_space_name(native.blend_mode_space));
  result["compositing_precision"] = text(compositing_precision_name(native.compositing_precision));
  result["float_supported"] = float_supported ? QJsonValue(*float_supported) : QJsonValue();
  result["rendering_space"] = text(rendering_space_name(native.rendering_space));
  QJsonArray artboards;
  for (const auto& board : native.artboards)
    artboards.append(QJsonObject{{"id", text(board.id.text())}, {"name", text(board.name)},
        {"output_profile", board.profile ? QJsonValue(text(color_profile_name(*board.profile))) : QJsonValue()},
        {"output_icc", icc_json(board.icc)}});
  result["artboards"] = artboards;
  result["objects"] = objects;
  result["overrides"] = overrides;
  result["overrides_truncated"] = native.overrides_truncated;
  result["choices"] = choice_lists();
  return result;
}

QJsonObject color_edit(const QJsonObject& params, EditorServices& editor) {
  ColorEditRequest request;
  request.kind = static_cast<ColorEditKind>(token(params, "kind", kKinds));
  const auto expected = state(object(params, "expected"), editor.automation.state());
  const auto refused = [&](const LifecycleRefusal& refusal) {
    return with_refusal(QJsonObject{{"state", state(editor.automation.state())}}, refusal, {});
  };
  using Kind = ColorEditKind;
  switch (request.kind) {
    case Kind::profile:
      request.profile = parsed<ColorProfile>(params, "profile", parse_color_profile);
      request.change = static_cast<ColorChange>(token(params, "change", kChanges));
      break;
    case Kind::cmyk_profile: {
      if (!params.contains("path")) throw Error("invalid_request", "path is an ICC file path or null (None)");
      request.change = static_cast<ColorChange>(token(params, "change", kChanges));
      auto file = icc_file(params, "path", IccUse::cmyk);
      if (file.refusal) return refused(*file.refusal);
      request.cmyk_profile = std::move(file.profile);
      break;
    }
    case Kind::proof_setup: {
      if (params.contains("profile")) {
        auto file = icc_file(params, "profile", IccUse::proof);
        if (file.refusal) return refused(*file.refusal);
        request.proof_profile = std::move(file.profile);
      }
      if (present(params, "intent")) request.proof_intent = static_cast<ProofIntent>(token(params, "intent", kProofIntents));
      if (present(params, "simulate_paper")) request.simulate_paper = flag(params, "simulate_paper");
      if (present(params, "simulate_ink")) request.simulate_ink = flag(params, "simulate_ink");
      break;
    }
    case Kind::blend_mode_space:
      request.blend_mode_space = parsed<BlendModeSpace>(params, "value", parse_blend_mode_space);
      break;
    case Kind::compositing_precision:
      request.compositing_precision = parsed<CompositingPrecision>(params, "value", parse_compositing_precision);
      break;
    case Kind::rendering_space:
      request.rendering_space = parsed<RenderingSpace>(params, "value", parse_rendering_space);
      break;
    case Kind::object_precision:
      request.targets = ids(params, "targets");
      if (string(params, "value", 32) != "inherit")
        request.object_precision = parsed<CompositingPrecision>(params, "value", parse_compositing_precision);
      break;
    case Kind::artboard_output: {
      request.artboard = string(params, "artboard", 128).toStdString();
      if (present(params, "profile") && present(params, "path"))
        throw Error("invalid_request", "Name profile or path, not both");
      if (present(params, "profile")) request.output_profile = parsed<ColorProfile>(params, "profile", parse_color_profile);
      auto file = icc_file(params, "path", IccUse::output);
      if (file.refusal) return refused(*file.refusal);
      request.output_icc = std::move(file.profile);
      break;
    }
  }
  if (request.kind == Kind::cmyk_profile && expected == editor.automation.state()) {
    prepare_cmyk(editor.session.document().color.cmyk_profile());
    prepare_cmyk(request.cmyk_profile);
  }
  const auto native = editor.automation.edit_color(expected, request);
  QJsonObject result{{"state", state(native.state)}, {"dirty", editor.session.dirty()}};
  if (native.refusal) return with_refusal(result, *native.refusal, native.refused);
  result["status"] = "committed";
  result["committed"] = true;
  result["kind"] = kKinds[static_cast<std::size_t>(request.kind)];
  result["history"] = QJsonObject{{"recorded", native.history_recorded},
      {"label", native.history_recorded ? QJsonValue(text(native.label)) : QJsonValue()}, {"stack", "document_undo"}};
  return result;
}
}  // namespace vecto_desktop::automation
