#pragma once
// Lens presets (TRACK-004 T4b): calibrated lenses saved by name in the user's settings, the same named
// preset list the Neighborhood and Output presets use (QSettings, at most 64 entries, names up to 80
// characters), so one calibration serves every shot from the same camera and lens. A preset keeps the
// frame size it was measured on: applying it to footage of another size scales it (same aspect only).
#include "vecto/core/tracking_lens.hpp"
#include <QtCore/QString>
#include <functional>
#include <vector>

class QMenu;
class QWidget;
namespace vecto::core { struct EditorServices; struct Uuid; }
namespace vecto::ui::windows {
struct LensPreset final {
  QString name;
  core::TrackingLens lens;   // known, the model's versioned id stored
  double width{}, height{};  // the frame it was measured on
};
inline constexpr int kLensPresetLimit = 64;
[[nodiscard]] std::vector<LensPreset> load_lens_presets();
bool save_lens_presets(const std::vector<LensPreset>&);  // replaces the whole list
// One preset saved (replacing the one of its name) or deleted; every other stored entry is kept as stored,
// those this build cannot read included (review m11). `full`: kLensPresetLimit entries are stored.
enum class LensPresetSave { saved, full, failed };
[[nodiscard]] bool lens_preset_exists(const QString& name);
LensPresetSave put_lens_preset(const LensPreset&);
bool delete_lens_preset(const QString& name);
// Asks for a name (replacing a preset of the same name after confirming) and saves the lens; false when
// cancelled. `failed` receives refusals (a full list, an unwritable settings file).
bool save_lens_preset(QWidget* parent, const core::TrackingLens&, double width, double height, const std::function<void(QString)>& failed);
// The Lens section's preset menu: each preset applies to the tracker (one undo step), then Save Lens as
// Preset… (the tracker's Known lens) and a Delete submenu. Rebuilt each time it opens.
void populate_lens_preset_menu(QMenu&, QWidget* parent, core::EditorServices&, const core::Uuid& tracker,
                               const std::function<void(QString)>& failed);
} // namespace vecto::ui::windows
