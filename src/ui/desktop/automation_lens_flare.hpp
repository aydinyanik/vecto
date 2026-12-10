#pragma once
#include <QtCore/QJsonObject>
#include <QtCore/QString>

namespace vecto::core { struct EditorServices; }
namespace vecto_desktop::automation {
// LF-1: the ordered elements and matching starter look of explicit Lens Flare FX (`lens_flare_describe`) and
// element / look edits (`lens_flare_edit`) on the editor thread.
[[nodiscard]] QJsonObject describe_lens_flares(vecto::core::EditorServices&, const QJsonObject& params);
[[nodiscard]] bool lens_flare_method(const QString& method);
[[nodiscard]] QJsonObject lens_flare_mutation(const QJsonObject& params, vecto::core::EditorServices&);
// LF-3: the preset library — `lens_flare_presets` (built-in and user presets, favourites) and
// `lens_flare_preset_edit` (save, rename, delete, duplicate, favorite, import, export).
[[nodiscard]] QJsonObject lens_flare_presets(const QJsonObject& params);
[[nodiscard]] QJsonObject lens_flare_preset_mutation(const QJsonObject& params, vecto::core::EditorServices&);
// LF-5: the built-in optical and lens-surface texture libraries (`lens_flare_textures`).
[[nodiscard]] QJsonObject lens_flare_textures();
}  // namespace vecto_desktop::automation
