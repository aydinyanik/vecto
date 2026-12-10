#pragma once
#include "vecto/core/brush_library.hpp"

#include <string>
#include <string_view>
#include <vector>

// Natural-media presets built from the embedded tip and grain masks
// (assets/brushes). Stamped image tips carry the shape; image grain layers carry
// the paper or pigment texture.
namespace vecto::core::brush_media {
class Presets final {
 public:
  explicit Presets(std::vector<BrushPreset>& result) : result_(result) {}
  void category(std::string name) { category_ = std::move(name); }
  // A stamped image-tip brush. The tip image spans `width`; marks inside it are
  // smaller (the masks keep a black margin).
  AppearanceEntry& add(std::string name, double width, std::string_view tip, double spacing);

 private:
  std::vector<BrushPreset>& result_;
  std::string category_;
};
// Pen pressure narrows the tip down to (1 - amount) of the width.
void pressure_size(AppearanceEntry& stroke, double amount);
// Per-dab opacity follows pressure from (1 - amount) to `maximum`.
void pressure_opacity(AppearanceEntry& stroke, double amount, double maximum = 1);
// Existing authored mappings: no preset-specific rendering or hidden dynamics.
void map(BrushMapping& mapping, BrushControl control, double minimum, double maximum);
void vary(BrushMapping& mapping, double amount, double frequency = 12);
void pressure_flow(AppearanceEntry& stroke, double minimum, double maximum);
// Related, independently shaped contact patches, using existing artwork variants.
void contact(AppearanceEntry& stroke, std::uint64_t seed, double length, double bristles);
void living_grain(BrushTextureLayer& layer, double light_pressure, double firm_pressure);
// An image grain layer. Canvas grain is paper fixed to the page (scale 1 spans
// kBrushPaperTile units); along-stroke grain follows the brush (scale per width).
BrushTextureLayer& grain(AppearanceEntry& stroke, std::string_view key, double strength, double scale,
                          BrushMappingSpace space = BrushMappingSpace::tip);
// Blot-like tips turn randomly per dab and per stroke so stamps never repeat.
void tumble(AppearanceEntry& stroke, double jitter = 180);
// Paint Layer paint mixing (vector strokes ignore wet media).
void wet_mix(AppearanceEntry& stroke, double wet, double load, double softening = 0);
// A secondary image tip masking the primary (Dual Brush), with its own grain.
void dual_tip(AppearanceEntry& stroke, std::string_view tip, double size, double spacing, double scatter,
              BrushMaskBlend blend, std::string_view grain_key = {});

void add_drawing_presets(Presets& presets);  // brush_preset_media.cpp
void add_paint_presets(Presets& presets);    // brush_preset_paint.cpp
}  // namespace vecto::core::brush_media
