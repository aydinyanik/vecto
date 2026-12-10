// Game-inspired palettes authored for Vecto; hardware-style sets are display approximations.
// Game Boy greens: https://pixelmint.app/palettes/game-boy
#include "swatch_preset_data.hpp"

namespace vecto::core::detail {
namespace {
constexpr PresetEntry kGame0[] = {
    {"", "#0F380F"},
    {"", "#306230"},
    {"", "#8BAC0F"},
    {"", "#9BBC0F"},
};
constexpr PresetEntry kGame1[] = {
    {"", "#181818"},
    {"", "#606060"},
    {"", "#A8A8A8"},
    {"", "#E8E8E8"},
};
constexpr PresetEntry kGame2[] = {
    {"", "#211200"},
    {"", "#694000"},
    {"", "#BE850D"},
    {"", "#FFE6A0"},
};
constexpr PresetEntry kGame3[] = {
    {"", "#102B28"},
    {"", "#286357"},
    {"", "#78AD89"},
    {"", "#D8EDB6"},
};
constexpr PresetEntry kGame4[] = {
    {"", "#101C39"},
    {"", "#345577"},
    {"", "#80A8B5"},
    {"", "#D8EEDB"},
};
constexpr PresetEntry kGame5[] = {
    {"", "#160000"},
    {"", "#580909"},
    {"", "#B92020"},
    {"", "#FF6250"},
};
constexpr PresetEntry kGame6[] = {
    {"", "#000000"},
    {"", "#0000FF"},
    {"", "#FF0000"},
    {"", "#FF00FF"},
    {"", "#00FF00"},
    {"", "#00FFFF"},
    {"", "#FFFF00"},
    {"", "#FFFFFF"},
};
constexpr PresetEntry kGame7[] = {
    {"", "#000000"},
    {"", "#55FFFF"},
    {"", "#FF55FF"},
    {"", "#FFFFFF"},
};
constexpr PresetEntry kGame8[] = {
    {"", "#000000"},
    {"", "#55FF55"},
    {"", "#FF5555"},
    {"", "#FFFF55"},
};
constexpr PresetEntry kGame9[] = {
    {"", "#000000"},
    {"", "#000080"},
    {"", "#008000"},
    {"", "#008080"},
    {"", "#800000"},
    {"", "#800080"},
    {"", "#808000"},
    {"", "#C0C0C0"},
    {"", "#808080"},
    {"", "#0000FF"},
    {"", "#00FF00"},
    {"", "#00FFFF"},
    {"", "#FF0000"},
    {"", "#FF00FF"},
    {"", "#FFFF00"},
    {"", "#FFFFFF"},
};
constexpr PresetEntry kGame10[] = {
    {"", "#031008"},
    {"", "#123D1D"},
    {"", "#368B39"},
    {"", "#A1F07A"},
};
constexpr PresetEntry kGame11[] = {
    {"", "#100A04"},
    {"", "#51300F"},
    {"", "#AC6E21"},
    {"", "#F4C369"},
};
constexpr PresetEntry kGame12[] = {
    {"", "#16162B"},
    {"", "#382B56"},
    {"", "#6B386B"},
    {"", "#AD416A"},
    {"", "#E66B62"},
    {"", "#F5AC72"},
    {"", "#F9E5AA"},
    {"", "#FFFFF1"},
    {"", "#2B4D74"},
    {"", "#367D9D"},
    {"", "#54B9B3"},
    {"", "#92D69B"},
    {"", "#52643B"},
    {"", "#947147"},
    {"", "#C3A47D"},
    {"", "#B9B2C4"},
};
constexpr PresetEntry kGame13[] = {
    {"", "#090D24"},
    {"", "#202C5A"},
    {"", "#65347D"},
    {"", "#B3379B"},
    {"", "#FF4B91"},
    {"", "#FFAC76"},
    {"", "#FFE9AD"},
    {"", "#136F87"},
    {"", "#24BDCB"},
    {"", "#A4F9E7"},
};
constexpr PresetEntry kGame14[] = {
    {"", "#060914"},
    {"", "#17312C"},
    {"", "#267048"},
    {"", "#61C766"},
    {"", "#C8F582"},
    {"", "#F4FFCB"},
};
constexpr PresetEntry kGame15[] = {
    {"", "#282044"},
    {"", "#5F3D83"},
    {"", "#9B65B5"},
    {"", "#E68AD1"},
    {"", "#FFC3DA"},
    {"", "#FFEFC5"},
    {"", "#4C779F"},
    {"", "#6ABAC5"},
    {"", "#A5E6CF"},
};
constexpr PresetEntry kGame16[] = {
    {"", "#191622"},
    {"", "#443044"},
    {"", "#7A3D4C"},
    {"", "#BE5653"},
    {"", "#E98F67"},
    {"", "#F9C791"},
    {"", "#304451"},
    {"", "#4F7382"},
    {"", "#81A8AC"},
    {"", "#C2CBC0"},
};
constexpr PresetEntry kGame17[] = {
    {"", "#140C25"},
    {"", "#40245C"},
    {"", "#8D3675"},
    {"", "#DE4E8E"},
    {"", "#FF9966"},
    {"", "#FFE18B"},
    {"", "#145C73"},
    {"", "#22A5A5"},
    {"", "#8DE0BD"},
    {"", "#F9F6DD"},
};
constexpr PresetEntry kGame18[] = {
    {"", "#101E21"},
    {"", "#263C30"},
    {"", "#3F6039"},
    {"", "#729148"},
    {"", "#A4B869"},
    {"", "#DAE1A0"},
    {"", "#674737"},
    {"", "#A8754C"},
    {"", "#D8AA72"},
    {"", "#F8DFA5"},
};
constexpr PresetEntry kGame19[] = {
    {"", "#251A2F"},
    {"", "#573044"},
    {"", "#91504E"},
    {"", "#C87758"},
    {"", "#EDA86F"},
    {"", "#F8D899"},
    {"", "#FDF1CC"},
    {"", "#37576A"},
    {"", "#568C9A"},
    {"", "#95BBC0"},
};
constexpr PresetEntry kGame20[] = {
    {"", "#081B35"},
    {"", "#123C60"},
    {"", "#20658B"},
    {"", "#3299B3"},
    {"", "#70C4C1"},
    {"", "#B8E3D2"},
    {"", "#F4F3C9"},
    {"", "#CBA06B"},
    {"", "#90624D"},
};
constexpr PresetEntry kGame21[] = {
    {"", "#10121D"},
    {"", "#272D3D"},
    {"", "#465069"},
    {"", "#73778B"},
    {"", "#A7A5AD"},
    {"", "#DAD3C0"},
    {"", "#593C41"},
    {"", "#94624D"},
    {"", "#C7985F"},
    {"", "#E6CE89"},
};
constexpr PresetEntry kGame22[] = {
    {"", "#17243E"},
    {"", "#344B70"},
    {"", "#607CA0"},
    {"", "#95B5C8"},
    {"", "#C8DDE2"},
    {"", "#F5F5E7"},
    {"", "#59507A"},
    {"", "#9B80A3"},
    {"", "#D3B1BF"},
};
constexpr PresetEntry kGame23[] = {
    {"", "#211A25"},
    {"", "#51323A"},
    {"", "#865044"},
    {"", "#BA744B"},
    {"", "#D8A45B"},
    {"", "#E9CC85"},
    {"", "#F9EBC0"},
    {"", "#39483A"},
    {"", "#687B48"},
    {"", "#9BA766"},
};
constexpr PresetEntry kGame24[] = {
    {"", "#0B1025"},
    {"", "#252044"},
    {"", "#502B68"},
    {"", "#923D8F"},
    {"", "#DC5C9A"},
    {"", "#FF9CAD"},
    {"", "#154F6C"},
    {"", "#258E9D"},
    {"", "#6ED8CC"},
    {"", "#DCF5DB"},
};
constexpr PresetEntry kGame25[] = {
    {"", "#121E29"},
    {"", "#25443C"},
    {"", "#3C775A"},
    {"", "#7CAD66"},
    {"", "#C9D87D"},
    {"", "#EFF5B7"},
    {"", "#483A65"},
    {"", "#866291"},
    {"", "#C394A8"},
};
constexpr PresetEntry kGame26[] = {
    {"", "#211926"},
    {"", "#48303B"},
    {"", "#794340"},
    {"", "#B96548"},
    {"", "#DC9664"},
    {"", "#F2C98A"},
    {"", "#FAEAC6"},
    {"", "#304452"},
    {"", "#577A88"},
    {"", "#93ADB2"},
};
constexpr PresetEntry kGame27[] = {
    {"", "#101521"},
    {"", "#293345"},
    {"", "#49586B"},
    {"", "#758A98"},
    {"", "#ACBCC0"},
    {"", "#E5E8DC"},
    {"", "#224E69"},
    {"", "#338FA0"},
    {"", "#83D1CC"},
    {"", "#CE6154"},
};
constexpr PresetEntry kGame28[] = {
    {"", "#071B25"},
    {"", "#103D50"},
    {"", "#146C80"},
    {"", "#2BA7AC"},
    {"", "#76D6CE"},
    {"", "#C5F2DF"},
    {"", "#362754"},
    {"", "#6C4F87"},
    {"", "#B18DB9"},
};
constexpr PresetEntry kGame29[] = {
    {"", "#16142D"},
    {"", "#392650"},
    {"", "#6C3B72"},
    {"", "#A85288"},
    {"", "#D97991"},
    {"", "#F3A986"},
    {"", "#FFDAAC"},
    {"", "#243D62"},
    {"", "#41678E"},
    {"", "#84A4B8"},
};
constexpr SwatchPresetTable kGames[] = {
    {"Game Boy", "Game / Handheld", false, kGame0},
    {"Pocket Gray", "Game / Handheld", false, kGame1},
    {"Amber LCD", "Game / Handheld", false, kGame2},
    {"Mint LCD", "Game / Handheld", false, kGame3},
    {"Blue LCD", "Game / Handheld", false, kGame4},
    {"Red LED", "Game / Handheld", false, kGame5},
    {"8-Bit RGB", "Game / Classic Computer", false, kGame6},
    {"Cyan Magenta 4", "Game / Classic Computer", false, kGame7},
    {"Green Amber 4", "Game / Classic Computer", false, kGame8},
    {"Desktop 16", "Game / Classic Computer", false, kGame9},
    {"Phosphor Green", "Game / Classic Computer", false, kGame10},
    {"Terminal Amber", "Game / Classic Computer", false, kGame11},
    {"Arcade 8-Bit", "Game / Arcade", false, kGame12},
    {"Neon Racer", "Game / Arcade", false, kGame13},
    {"Space Invaders", "Game / Arcade", false, kGame14},
    {"Bubble Pop", "Game / Arcade", false, kGame15},
    {"Beat Em Up", "Game / Arcade", false, kGame16},
    {"Pinball", "Game / Arcade", false, kGame17},
    {"Forest Quest", "Game / Adventure", false, kGame18},
    {"Desert Caravan", "Game / Adventure", false, kGame19},
    {"Ocean Quest", "Game / Adventure", false, kGame20},
    {"Dungeon Crawler", "Game / Adventure", false, kGame21},
    {"Snow Kingdom", "Game / Adventure", false, kGame22},
    {"Autumn Village", "Game / Adventure", false, kGame23},
    {"Cyber City", "Game / Sci-Fi", false, kGame24},
    {"Alien Planet", "Game / Sci-Fi", false, kGame25},
    {"Mars Colony", "Game / Sci-Fi", false, kGame26},
    {"Starship Steel", "Game / Sci-Fi", false, kGame27},
    {"Hologram", "Game / Sci-Fi", false, kGame28},
    {"Cosmic Sunset", "Game / Sci-Fi", false, kGame29},
};
} // namespace
std::span<const SwatchPresetTable> game_swatch_presets() noexcept { return kGames; }
} // namespace vecto::core::detail
