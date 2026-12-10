#include "lens_presets.hpp"
#include "product_dialog.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/motion_tracking.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/tracking_commands.hpp"
#include <QtCore/QSettings>
#include <QtCore/QVariant>
#include <QtWidgets/QMenu>
#include <algorithm>
#include <cmath>

namespace vecto::ui::windows {
namespace {
const QString kKey = QStringLiteral("tracking/lensPresets");
QString lens_label(const LensPreset& preset) {
  return QStringLiteral("%1 — %2 × %3, %4 px").arg(preset.name).arg(preset.width, 0, 'f', 0).arg(preset.height, 0, 'f', 0)
      .arg(preset.lens.focal, 0, 'f', 1);
}
} // namespace

std::vector<LensPreset> load_lens_presets() {
  std::vector<LensPreset> result;
  for (const auto& value : QSettings{}.value(kKey).toList()) {
    if (int(result.size()) >= kLensPresetLimit) break;
    const auto map = value.toMap();
    LensPreset preset;
    preset.name = map.value(QStringLiteral("name")).toString().trimmed();
    const auto model = core::lens_model_of_id(map.value(QStringLiteral("model")).toString().toStdString());
    bool valid = !preset.name.isEmpty() && preset.name.size() <= 80 && model;
    const auto number = [&](const char* name) {
      bool ok{};
      const double v = map.value(QString::fromLatin1(name)).toDouble(&ok);
      valid = valid && ok && std::isfinite(v);
      return v;
    };
    auto& lens = preset.lens;
    lens.known = true;
    if (model) lens.model = *model;
    lens.focal = number("focal");
    lens.center = {number("centerX"), number("centerY")};
    lens.set_terms({number("k1"), number("k2"), number("k3"), number("p1"), number("p2")});
    preset.width = number("width");
    preset.height = number("height");
    if (valid && core::valid_tracking_lens(lens, preset.width, preset.height)) result.push_back(std::move(preset));
  }
  return result;
}

namespace {
QVariantMap preset_map(const LensPreset& preset) {
    QVariantMap map;
    map[QStringLiteral("name")] = preset.name;
    map[QStringLiteral("model")] = QString::fromUtf8(core::lens_model_id(preset.lens.model).data(), qsizetype(core::lens_model_id(preset.lens.model).size()));
    map[QStringLiteral("focal")] = preset.lens.focal;
    map[QStringLiteral("centerX")] = preset.lens.center.x;
    map[QStringLiteral("centerY")] = preset.lens.center.y;
    map[QStringLiteral("k1")] = preset.lens.k1; map[QStringLiteral("k2")] = preset.lens.k2; map[QStringLiteral("k3")] = preset.lens.k3;
    map[QStringLiteral("p1")] = preset.lens.p1; map[QStringLiteral("p2")] = preset.lens.p2;
    map[QStringLiteral("width")] = preset.width; map[QStringLiteral("height")] = preset.height;
    return map;
}
// The stored list as it is: entries this build cannot read (another build's model, a hand edit) are kept
// verbatim when one preset is saved or deleted (review m11).
QVariantList stored_presets() { return QSettings{}.value(kKey).toList(); }
QString stored_name(const QVariant& value) { return value.toMap().value(QStringLiteral("name")).toString().trimmed(); }
bool store_presets(const QVariantList& list) {
  QSettings settings;
  settings.setValue(kKey, list);
  settings.sync();
  return settings.status() == QSettings::NoError;
}
} // namespace

bool save_lens_presets(const std::vector<LensPreset>& presets) {
  QVariantList list;
  for (const auto& preset : presets) list.push_back(preset_map(preset));
  return store_presets(list);
}
bool lens_preset_exists(const QString& name) {
  return std::ranges::any_of(stored_presets(), [&](const QVariant& value) { return stored_name(value) == name; });
}
LensPresetSave put_lens_preset(const LensPreset& preset) {
  auto list = stored_presets();
  const auto found = std::ranges::find_if(list, [&](const QVariant& value) { return stored_name(value) == preset.name; });
  if (found != list.end()) *found = preset_map(preset);
  else if (list.size() >= kLensPresetLimit) return LensPresetSave::full;
  else list.push_back(preset_map(preset));
  return store_presets(list) ? LensPresetSave::saved : LensPresetSave::failed;
}
bool delete_lens_preset(const QString& name) {
  auto list = stored_presets();
  list.removeIf([&](const QVariant& value) { return stored_name(value) == name; });
  return store_presets(list);
}

bool save_lens_preset(QWidget* parent, const core::TrackingLens& lens, double width, double height, const std::function<void(QString)>& failed) {
  if (!lens.known || !core::valid_tracking_lens(lens, width, height)) { failed(QStringLiteral("There is no calibrated lens to save")); return false; }
  const auto name = prompt_text(parent, QStringLiteral("Save Lens Preset"), QStringLiteral("Name"), {}, QStringLiteral("Save"),
                                QStringLiteral("tracking.lens.preset-name")).value_or(QString{}).trimmed();
  if (name.isEmpty()) return false;
  if (name.size() > 80) { failed(QStringLiteral("Preset names are limited to 80 characters")); return false; }
  if (lens_preset_exists(name) &&
      !confirm_action(parent, QStringLiteral("Replace Lens Preset"), QStringLiteral("A lens preset named \"%1\" exists. Replace it?").arg(name),
                      QStringLiteral("Replace"), ProductDialog::ButtonRole::destructive))
    return false;
  switch (put_lens_preset({name, lens, width, height})) {
    case LensPresetSave::saved: return true;
    case LensPresetSave::full: failed(QStringLiteral("The lens preset list is full: delete a preset first")); return false;
    case LensPresetSave::failed: break;
  }
  failed(QStringLiteral("Could not save the lens presets"));
  return false;
}

void populate_lens_preset_menu(QMenu& menu, QWidget* parent, core::EditorServices& editor, const core::Uuid& tracker,
                               const std::function<void(QString)>& failed) {
  menu.clear();
  const auto presets = load_lens_presets();
  if (presets.empty()) menu.addAction(QStringLiteral("No lens presets"))->setEnabled(false);
  for (std::size_t i = 0; i < presets.size(); ++i) {
    auto* action = menu.addAction(lens_label(presets[i]));
    action->setObjectName(QStringLiteral("tracking.lens.preset.%1").arg(i));
    action->setToolTip(QStringLiteral("Apply this lens as the footage's Known lens"));
    QObject::connect(action, &QAction::triggered, &menu, [&editor, tracker, preset = presets[i], failed] {
      const auto* intent = editor.session.document().motion_tracking.find(tracker);
      const double width = intent ? double(intent->source.width) : 0, height = intent ? double(intent->source.height) : 0;
      const auto result = editor.tracking.apply_measured_lens(tracker, preset.lens, preset.width, preset.height, "Apply Lens Preset");
      if (!result.ok && !result.message.empty()) failed(QString::fromStdString(result.message));
      // A rescaled preset says so, and what that assumes (review m6).
      if (result.ok && (width != preset.width || height != preset.height))
        editor.tracking.status(QStringLiteral("Lens preset \"%1\" applied, scaled from %2 × %3 to %4 × %5: this assumes the footage is a uniform "
                                              "resize of the preset's frame (the same sensor area, no crop)")
                                   .arg(preset.name).arg(preset.width, 0, 'f', 0).arg(preset.height, 0, 'f', 0).arg(width, 0, 'f', 0)
                                   .arg(height, 0, 'f', 0).toStdString());
    });
  }
  menu.addSeparator();
  const auto* intent = editor.session.document().motion_tracking.find(tracker);
  auto* save = menu.addAction(QStringLiteral("Save Lens as Preset…"));
  save->setObjectName(QStringLiteral("tracking.lens.preset-save"));
  save->setEnabled(intent && intent->lens.known && intent->source.width > 0);
  QObject::connect(save, &QAction::triggered, &menu, [parent, &editor, tracker, failed] {
    const auto* current = editor.session.document().motion_tracking.find(tracker);
    if (current) save_lens_preset(parent, current->lens, double(current->source.width), double(current->source.height), failed);
  });
  auto* remove = menu.addMenu(QStringLiteral("Delete Preset"));
  remove->setObjectName(QStringLiteral("tracking.lens.preset-delete"));
  remove->setEnabled(!presets.empty());
  for (const auto& preset : presets) {
    auto* action = remove->addAction(preset.name);
    QObject::connect(action, &QAction::triggered, &menu, [name = preset.name, failed] {
      if (!delete_lens_preset(name)) failed(QStringLiteral("Could not save the lens presets"));
    });
  }
}
} // namespace vecto::ui::windows
