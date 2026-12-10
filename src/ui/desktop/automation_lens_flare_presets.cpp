#include "automation_lens_flare.hpp"
#include "automation_protocol.hpp"
#include "../windows/lens_flare_preset_store.hpp"
#include "vecto/core/automation_lens_flare.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"

#include <QtCore/QJsonArray>

// LF-3: the Lens Flare preset library over the bridge — list/describe the built-in and
// user presets (`lens_flare_presets`) and library edits (`lens_flare_preset_edit`: save
// from an FX, rename, delete, duplicate, favorite, import, export) through the same
// store as the gallery. Applying a preset is `lens_flare_edit` kind apply_preset /
// merge_preset (the gallery's Apply / Add Its Elements).
namespace vecto_desktop::automation {
using namespace vecto::core;
using vecto::ui::windows::LensFlarePresetStore;
namespace {
QJsonArray strings(const std::vector<std::string>& values) {
  QJsonArray list;
  for (const auto& value : values) list.append(text(value));
  return list;
}

QJsonObject preset_json(const LensFlarePreset& preset) {
  auto& store = LensFlarePresetStore::shared();
  QJsonArray kinds;
  for (const auto& element : preset.values.elements) kinds.append(text(lens_flare_enum_name(element.kind)));
  return QJsonObject{{"id", text(preset.id)}, {"name", text(preset.name)}, {"category", text(preset.category)},
      {"tags", strings(preset.tags)}, {"builtin", preset.builtin}, {"favorite", store.favorite(preset.id)},
      {"elements", kinds}, {"groups", static_cast<qint64>(preset.values.groups.size())}};
}

std::string preset_id(const QJsonObject& params) {
  const auto id = string(params, "preset", 64).toStdString();
  if (!LensFlarePresetStore::shared().find(id)) throw Error("not_found", ("No Lens Flare preset " + id).c_str());
  return id;
}

std::vector<std::string> tags_of(const QJsonObject& params) {
  std::vector<std::string> tags;
  if (!params.contains("tags")) return tags;
  if (!params.value("tags").isArray()) throw Error("invalid_request", "tags is a list of short texts");
  const auto list = params.value("tags").toArray();
  if (list.size() > qsizetype(kLensFlareMaxPresetTags)) throw Error("limit_exceeded", "At most 8 tags");
  for (const auto& tag : list) {
    if (!tag.isString()) throw Error("invalid_request", "A tag is text");
    tags.push_back(tag.toString().toStdString());
  }
  return tags;
}

QJsonObject committed(EditorServices& editor, const QString& kind, QJsonObject extra = {}) {
  QJsonObject result{{"state", state(editor.automation.state())}, {"status", "committed"}, {"committed", true},
      {"kind", kind}, {"history", QJsonObject{{"recorded", false}, {"label", QJsonValue()}, {"stack", "none"}}}};
  for (auto it = extra.begin(); it != extra.end(); ++it) result[it.key()] = it.value();
  return result;
}

void check(const QString& error, const char* code = "refused") {
  if (!error.isEmpty()) throw Error(code, error.toStdString().c_str());
}
} // namespace

QJsonObject lens_flare_presets(const QJsonObject& params) {
  auto& store = LensFlarePresetStore::shared();
  QJsonArray presets;
  const auto filter = params.contains("category") ? string(params, "category", 64) : QString{};
  for (const auto* preset : store.presets())
    if (filter.isEmpty() || filter == text(preset->category) ||
        (filter == QLatin1String("My Presets") && !preset->builtin) ||
        (filter == QLatin1String("Favorites") && store.favorite(preset->id)))
      presets.append(preset_json(*preset));
  QJsonArray categories;
  for (const auto category : lens_flare_preset_categories) categories.append(text(category));
  return QJsonObject{{"presets", presets}, {"categories", categories},
      {"user_limit", static_cast<qint64>(kLensFlareMaxUserPresets)}};
}

QJsonObject lens_flare_textures() {
  // LF-5: the built-in texture libraries. A Textured element's `texture` takes an
  // optical name or index; the FX's `lens_flare.dirt_surface` a surface name (with
  // `lens_flare.dirt_source` "library").
  QJsonArray optical;
  for (std::size_t index = 0; index < kLensFlareOpticalTextures; ++index)
    optical.append(QJsonObject{{"index", static_cast<qint64>(index)},
        {"name", text(lens_flare_optical_texture_names[index])}, {"label", text(lens_flare_optical_texture_labels[index])}});
  QJsonArray surface;
  for (std::size_t index = 0; index < kLensFlareSurfaces; ++index)
    surface.append(QJsonObject{{"index", static_cast<qint64>(index)}, {"name", text(lens_flare_surface_names[index])},
                               {"label", text(lens_flare_surface_labels[index])}});
  return QJsonObject{{"optical", optical}, {"surface", surface}};
}

QJsonObject lens_flare_preset_mutation(const QJsonObject& params, EditorServices& editor) {
  auto& store = LensFlarePresetStore::shared();
  const auto kind = string(params, "kind", 32);
  if (kind == "save") {
    // The look, elements and groups of one Lens Flare FX, as Save as Preset… takes them.
    if (!params.value("effect").isObject()) throw Error("invalid_request", "effect is {style, effect}");
    const auto ref = params.value("effect").toObject();
    const std::vector<EffectRef> refs{EffectRef{string(ref, "style").toStdString(), string(ref, "effect").toStdString()}};
    const auto described = editor.automation.describe_lens_flares(refs);
    if (described.refusal || described.effects.empty())
      throw Error("not_found", described.refusal ? described.refusal->message.c_str() : "No Lens Flare FX");
    LensFlarePreset preset;
    preset.name = string(params, "name", 256).toStdString();
    preset.category = params.contains("category") ? string(params, "category", 64).toStdString()
                                                  : std::string(lens_flare_preset_categories[1]);
    preset.tags = tags_of(params);
    preset.values = capture_lens_flare_preset(described.effects.front().settings);
    const bool favorite = params.value("favorite").toBool(false);
    std::string created;
    check(store.save(std::move(preset), favorite, &created), "invalid_request");
    return committed(editor, kind, {{"preset", preset_json(*store.find(created))}});
  }
  if (kind == "import") {
    std::vector<std::string> created;
    check(store.import_file(string(params, "path", 4096), &created));
    QJsonArray presets;
    for (const auto& id : created) presets.append(preset_json(*store.find(id)));
    return committed(editor, kind, {{"presets", presets}});
  }
  if (kind == "export") {
    if (!params.value("presets").isArray()) throw Error("invalid_request", "presets is a list of preset IDs");
    std::vector<std::string> ids;
    for (const auto& id : params.value("presets").toArray()) {
      if (!id.isString()) throw Error("invalid_request", "A preset ID is text");
      ids.push_back(id.toString().toStdString());
    }
    check(store.export_file(ids, string(params, "path", 4096)));
    return committed(editor, kind, {{"path", params.value("path")}});
  }
  const auto id = preset_id(params);
  if (kind == "rename") {
    check(store.rename(id, string(params, "name", 256).toStdString()));
  } else if (kind == "delete") {
    check(store.remove(id));
    return committed(editor, kind, {{"preset", text(id)}});
  } else if (kind == "duplicate") {
    std::string created;
    check(store.duplicate(id, &created));
    return committed(editor, kind, {{"preset", preset_json(*store.find(created))}});
  } else if (kind == "favorite") {
    if (!params.value("favorite").isBool()) throw Error("invalid_request", "favorite is true or false");
    check(store.set_favorite(id, params.value("favorite").toBool()));
  } else {
    throw Error("invalid_request", "kind is save, rename, delete, duplicate, favorite, import or export");
  }
  return committed(editor, kind, {{"preset", preset_json(*store.find(id))}});
}
} // namespace vecto_desktop::automation
