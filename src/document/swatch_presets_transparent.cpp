// Built-in transparent gradient preset libraries: fades, scrims and vignettes,
// and glass/glow veils. Stops use #RRGGBBAA so alpha is authored per stop.
#include "swatch_preset_data.hpp"

namespace vecto::core::detail {
namespace {
constexpr PresetEntry kFades[] = {
    {"Black Fade", "#000000FF #00000000"},
    {"White Fade", "#FFFFFFFF #FFFFFF00"},
    {"Soft Shadow", "#000000B3 #00000000"},
    {"Text Scrim", "#00000000 #00000099"},
    {"Ink Fade", "#0B1D2AFF #0B1D2A00"},
    {"Coral Fade", "#FF7E5FFF #FF7E5F00"},
    {"Violet Fade", "#7B2FF7FF #7B2FF700"},
    {"Cyan Fade", "#00E5FFFF #00E5FF00"},
    {"Emerald Fade", "#009B77FF #009B7700"},
    {"Gold Fade", "#FFB400FF #FFB40000"},
    {"Vignette", "#00000000 #00000000 #000000B3"},
    {"Light Vignette", "#FFFFFF00 #FFFFFF00 #FFFFFFCC"},
};
constexpr PresetEntry kGlassGlow[] = {
    {"Frosted Glass", "#FFFFFF66 #FFFFFF1A"},
    {"Dark Glass", "#0000008C #00000033"},
    {"Sheen", "#FFFFFF00 #FFFFFFB3 #FFFFFF00"},
    {"Neon Pink Glow", "#FF2E88FF #FF2E8866 #FF2E8800"},
    {"Cyan Glow", "#00E5FFFF #00E5FF66 #00E5FF00"},
    {"Golden Glow", "#FFD23FFF #FFB62766 #FF8E3C00"},
    {"Aurora Veil", "#00FFC600 #00FFC680 #7B2FF780 #7B2FF700"},
    {"Sunset Veil", "#F7258500 #F72585A0 #FFB26BA0 #FFB26B00"},
    {"Light Leak", "#FF6A0000 #FF6A00B3 #FFE259B3 #FFE25900"},
    {"Rainbow Mist", "#FF75C366 #FFE83F66 #70E2FF66 #CD93FF66"},
};

constexpr SwatchPresetTable kLibraries[] = {
    {"Fades", "Transparent", false, kFades},
    {"Glass & Glow", "Transparent", false, kGlassGlow},
};
}  // namespace

std::span<const SwatchPresetTable> transparent_swatch_presets() noexcept { return kLibraries; }

}  // namespace vecto::core::detail
