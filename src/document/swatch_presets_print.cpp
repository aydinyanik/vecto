// Built-in swatch preset libraries for print, authored as CMYK percentages
// (c/m/y/k) so values never leave the press gamut. Riso-style inks are Spot
// swatches with generic names approximating common stencil-duplicator inks.
#include "swatch_preset_data.hpp"

namespace vecto::core::detail {
namespace {
constexpr PresetEntry kProcessEssentials[] = {
    {"Cyan", "100/0/0/0"},
    {"Magenta", "0/100/0/0"},
    {"Yellow", "0/0/100/0"},
    {"Black", "0/0/0/100"},
    {"Red M+Y", "0/100/100/0"},
    {"Green C+Y", "100/0/100/0"},
    {"Blue C+M", "100/100/0/0"},
    {"Rich Black", "50/40/40/100"},
    {"Cool Rich Black", "60/30/20/100"},
    {"Warm Rich Black", "20/50/40/100"},
    {"Paper", "0/0/0/0"},
    {"Registration", "100/100/100/100"},
};
constexpr PresetEntry kPrintSafeVividsCoated[] = {
    {"Warm Red", "0/90/85/0"},
    {"Poppy", "0/75/90/0"},
    {"Orange", "0/60/100/0"},
    {"Sun Yellow", "0/15/100/0"},
    {"Lime", "40/0/100/0"},
    {"Kelly Green", "85/0/100/0"},
    {"Teal", "85/0/40/0"},
    {"Sky", "70/10/0/0"},
    {"Process Blue", "100/60/0/0"},
    {"Ultramarine", "100/85/0/0"},
    {"Violet", "70/90/0/0"},
    {"Hot Pink", "0/85/0/0"},
    {"Berry", "20/100/30/10"},
    {"Coral", "0/60/50/0"},
};
constexpr PresetEntry kPrintSafeSoftUncoated[] = {
    {"Brick", "0/75/70/10"},
    {"Apricot", "0/45/65/0"},
    {"Butter", "0/10/70/0"},
    {"Leaf", "55/0/85/0"},
    {"Seafoam", "55/0/35/0"},
    {"Harbour", "85/35/0/10"},
    {"Iris", "60/65/0/0"},
    {"Rose", "0/65/20/0"},
    {"Ink Navy", "100/70/0/40"},
    {"Deep Plum", "55/90/20/30"},
};
constexpr PresetEntry kProcessTints[] = {
    {"C10", "10/0/0/0"},
    {"C20", "20/0/0/0"},
    {"C30", "30/0/0/0"},
    {"C50", "50/0/0/0"},
    {"C70", "70/0/0/0"},
    {"C100", "100/0/0/0"},
    {"M10", "0/10/0/0"},
    {"M20", "0/20/0/0"},
    {"M30", "0/30/0/0"},
    {"M50", "0/50/0/0"},
    {"M70", "0/70/0/0"},
    {"M100", "0/100/0/0"},
    {"Y10", "0/0/10/0"},
    {"Y20", "0/0/20/0"},
    {"Y30", "0/0/30/0"},
    {"Y50", "0/0/50/0"},
    {"Y70", "0/0/70/0"},
    {"Y100", "0/0/100/0"},
    {"K10", "0/0/0/10"},
    {"K20", "0/0/0/20"},
    {"K30", "0/0/0/30"},
    {"K50", "0/0/0/50"},
    {"K70", "0/0/0/70"},
    {"K100", "0/0/0/100"},
};
constexpr PresetEntry kPrintGreys[] = {
    {"K10", "0/0/0/10"},
    {"K25", "0/0/0/25"},
    {"K40", "0/0/0/40"},
    {"K55", "0/0/0/55"},
    {"K70", "0/0/0/70"},
    {"K85", "0/0/0/85"},
    {"Cool 1", "20/10/5/0"},
    {"Cool 2", "45/25/15/5"},
    {"Cool 3", "65/45/30/25"},
    {"Warm 1", "5/10/15/0"},
    {"Warm 2", "15/25/30/10"},
    {"Warm 3", "30/40/45/35"},
};
constexpr PresetEntry kRisoStyleSpotInks[] = {
    {"Fluoro Pink", "#FF48B0"},
    {"Bright Red", "#F15060"},
    {"Orange", "#FF6C2F"},
    {"Sunflower", "#FFE800"},
    {"Green", "#00A95C"},
    {"Teal", "#00838A"},
    {"Aqua", "#5EC8E5"},
    {"Medium Blue", "#3255A4"},
    {"Purple", "#765BA7"},
    {"Burgundy", "#914E72"},
    {"Black", "#000000"},
};
constexpr PresetEntry kPrintGradients[] = {
    {"Cyan > Magenta", "100/0/0/0 100/100/0/0 0/100/0/0"},
    {"Magenta > Yellow", "0/100/0/0 0/100/100/0 0/0/100/0"},
    {"Yellow > Cyan", "0/0/100/0 100/0/100/0 100/0/0/0"},
    {"Rich Black Fade", "50/40/40/100 0/0/0/0"},
    {"Cyan Duotone", "100/60/0/40 100/0/0/0 15/0/0/0"},
    {"Warm Sunset", "0/100/30/0 0/60/100/0 0/10/100/0"},
};

constexpr SwatchPresetTable kLibraries[] = {
    {"Process Essentials", "Print", false, kProcessEssentials},
    {"Print-Safe Vivids (Coated)", "Print", false, kPrintSafeVividsCoated},
    {"Print-Safe Soft (Uncoated)", "Print", false, kPrintSafeSoftUncoated},
    {"Process Tints", "Print", false, kProcessTints},
    {"Print Greys", "Print", false, kPrintGreys},
    {"Riso-Style Spot Inks", "Print", true, kRisoStyleSpotInks},
    {"Print Gradients", "Print", false, kPrintGradients},
};
}  // namespace

std::span<const SwatchPresetTable> print_swatch_presets() noexcept { return kLibraries; }

}  // namespace vecto::core::detail
