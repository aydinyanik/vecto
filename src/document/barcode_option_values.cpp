#include "vecto/core/barcode_options.hpp"

#include <zint.h>

#include <algorithm>
#include <array>
#include <initializer_list>
#include <string>
#include <utility>

namespace vecto::core {
namespace {

// Values follow the pinned Zint 2.16.0 manual (docs/manual.txt, sections 6 and
// the --secure, --vers, --mode, --cols, --rows and --mask summaries).

bool one_of(int value, std::initializer_list<int> values) noexcept {
  return std::ranges::find(values, value) != values.end();
}

BarcodeOptionValues choices(int automatic, std::string automatic_label,
                            std::vector<BarcodeOptionChoice> values) {
  BarcodeOptionValues result;
  result.automatic = automatic;
  if (!automatic_label.empty()) {
    values.insert(values.begin(), BarcodeOptionChoice{automatic, std::move(automatic_label)});
  }
  result.choices = std::move(values);
  result.minimum = result.choices.front().value;
  result.maximum = result.choices.front().value;
  for (const auto& choice : result.choices) {
    result.minimum = std::min(result.minimum, double(choice.value));
    result.maximum = std::max(result.maximum, double(choice.value));
  }
  return result;
}

BarcodeOptionValues numbered(int automatic, std::string automatic_label, int first, int last,
                             std::string_view suffix = {}) {
  std::vector<BarcodeOptionChoice> values;
  for (int value = first; value <= last; ++value) {
    values.push_back({value, std::to_string(value) + std::string(suffix)});
  }
  return choices(automatic, std::move(automatic_label), std::move(values));
}

BarcodeOptionValues range(int automatic, int minimum, int maximum) {
  BarcodeOptionValues result;
  result.automatic = automatic;
  result.minimum = minimum;
  result.maximum = maximum;
  return result;
}

std::string square(int modules) {
  return std::to_string(modules) + " × " + std::to_string(modules);
}

std::optional<BarcodeOptionValues> encoding_mode(int type) {
  switch (type) {
    case BARCODE_CODE16K:
      return numbered(-1, "Automatic", 2, 16);
    case BARCODE_CODE49:
      return numbered(-1, "Automatic", 2, 8);
    case BARCODE_CODABLOCKF:
    case BARCODE_HIBC_BLOCKF:
      return numbered(-1, "Automatic", 1, 44);
    case BARCODE_PDF417:
    case BARCODE_PDF417COMP:
    case BARCODE_HIBC_PDF: {
      std::vector<BarcodeOptionChoice> values;
      for (int level = 0; level <= 8; ++level) {
        values.push_back({level, "Level " + std::to_string(level) + " · " +
            std::to_string(1 << (level + 1)) + " codewords"});
      }
      return choices(-1, "Automatic", std::move(values));
    }
    case BARCODE_AZTEC:
    case BARCODE_HIBC_AZTEC:
      return choices(-1, "Automatic", {{1, "Level 1 · 10%"}, {2, "Level 2 · 23%"},
          {3, "Level 3 · 36%"}, {4, "Level 4 · 50%"}});
    case BARCODE_HANXIN:
      return choices(-1, "Automatic", {{1, "L1 · 8%"}, {2, "L2 · 15%"},
          {3, "L3 · 23%"}, {4, "L4 · 30%"}});
    case BARCODE_GRIDMATRIX:
      return choices(-1, "Automatic", {{1, "Level 1 · 10%"}, {2, "Level 2 · 20%"},
          {3, "Level 3 · 30%"}, {4, "Level 4 · 40%"}, {5, "Level 5 · 50%"}});
    case BARCODE_ULTRA:
      return choices(-1, "Automatic", {{1, "EC0 · 0%"}, {2, "EC1 · 5%"}, {3, "EC2 · 9%"},
          {4, "EC3 · 17%"}, {5, "EC4 · 25%"}, {6, "EC5 · 33%"}});
    case BARCODE_MAXICODE:
      return choices(-1, "Automatic", {
          {2, "Mode 2 · Carrier message, numeric postcode"},
          {3, "Mode 3 · Carrier message, alphanumeric postcode"},
          {4, "Mode 4 · Standard symbol"},
          {5, "Mode 5 · Full error correction"},
          {6, "Mode 6 · Reader programming"}});
    case BARCODE_GS1_128_CC:
      return choices(-1, "Automatic", {{1, "CC-A"}, {2, "CC-B"}, {3, "CC-C"}});
    default:
      break;
  }
  if ((type >= BARCODE_GS1_128_CC && type <= BARCODE_DBAR_EXPSTK_CC) ||
      type == BARCODE_EAN8_CC || type == BARCODE_EAN13_CC) {
    return choices(-1, "Automatic", {{1, "CC-A"}, {2, "CC-B"}});
  }
  return std::nullopt;
}

std::optional<BarcodeOptionValues> check_digits(int type) {
  if (one_of(type, {BARCODE_C25STANDARD, BARCODE_C25INTER, BARCODE_C25IATA, BARCODE_C25LOGIC,
                    BARCODE_C25IND, BARCODE_CODE39, BARCODE_EXCODE39, BARCODE_LOGMARS})) {
    return choices(0, {}, {{0, "None"}, {1, "Add check digit"}, {2, "Add hidden check digit"}});
  }
  switch (type) {
    case BARCODE_CODE11:
      return choices(0, {}, {{0, "Two check digits"}, {1, "One check digit"}, {2, "No check digits"}});
    case BARCODE_CODABAR:
      return choices(0, {}, {{0, "None"}, {1, "Add hidden check character"},
          {2, "Add visible check character"}});
    case BARCODE_CODE93:
    case BARCODE_PLESSEY:
      return choices(0, {}, {{0, "Hidden check characters"}, {1, "Visible check characters"}});
    case BARCODE_MSI_PLESSEY: {
      constexpr std::array<std::string_view, 6> names{"Modulo 10", "Modulo 10 + Modulo 10",
          "Modulo 11 (IBM)", "Modulo 11 (IBM) + Modulo 10", "Modulo 11 (NCR)",
          "Modulo 11 (NCR) + Modulo 10"};
      std::vector<BarcodeOptionChoice> values{{0, "None"}};
      for (int index = 0; index < 6; ++index) {
        values.push_back({index + 1, std::string(names[index])});
      }
      for (int index = 0; index < 6; ++index) {
        values.push_back({index + 11, std::string(names[index]) + ", hidden"});
      }
      return choices(0, {}, std::move(values));
    }
    default:
      return std::nullopt;
  }
}

std::optional<BarcodeOptionValues> symbol_version(int type) {
  if (auto digits = check_digits(type)) {
    return digits;
  }
  if (one_of(type, {BARCODE_UPCA, BARCODE_UPCA_CHK, BARCODE_UPCA_CC})) {
    return numbered(0, "Default", 9, 12, " modules");
  }
  if (one_of(type, {BARCODE_EAN8, BARCODE_EAN13, BARCODE_UPCE,
                    BARCODE_UPCE_CHK, BARCODE_ISBNX, BARCODE_UPCE_CC,
                    BARCODE_EAN8_CC, BARCODE_EAN13_CC})) {
    return numbered(0, "Default", 7, 12, " modules");
  }
  switch (type) {
    case BARCODE_PDF417:
    case BARCODE_PDF417COMP:
    case BARCODE_HIBC_PDF:
      return numbered(0, "Automatic", 1, 30);
    case BARCODE_MICROPDF417:
    case BARCODE_HIBC_MICPDF:
      return numbered(0, "Automatic", 1, 4);
    case BARCODE_CODABLOCKF:
    case BARCODE_HIBC_BLOCKF:
      return numbered(0, "Automatic", 9, 67);
    case BARCODE_DBAR_EXPSTK:
    case BARCODE_DBAR_EXPSTK_CC:
      return numbered(0, "Automatic", 1, 11);
    case BARCODE_DOTCODE:
      return range(0, 5, 200);
    case BARCODE_DATAMATRIX:
    case BARCODE_HIBC_DM: {
      constexpr std::array<std::pair<int, int>, 48> sizes{{
          {10, 10}, {12, 12}, {14, 14}, {16, 16}, {18, 18}, {20, 20}, {22, 22}, {24, 24},
          {26, 26}, {32, 32}, {36, 36}, {40, 40}, {44, 44}, {48, 48}, {52, 52}, {64, 64},
          {72, 72}, {80, 80}, {88, 88}, {96, 96}, {104, 104}, {120, 120}, {132, 132}, {144, 144},
          {8, 18}, {8, 32}, {12, 26}, {12, 36}, {16, 36}, {16, 48}, {8, 48}, {8, 64},
          {8, 80}, {8, 96}, {8, 120}, {8, 144}, {12, 64}, {12, 88}, {16, 64}, {20, 36},
          {20, 44}, {20, 64}, {22, 48}, {24, 48}, {24, 64}, {26, 40}, {26, 48}, {26, 64}}};
      std::vector<BarcodeOptionChoice> values;
      for (int index = 0; index < 48; ++index) {
        auto label = std::to_string(sizes[index].first) + " × " + std::to_string(sizes[index].second);
        if (index >= 30) {
          label += " (DMRE)";
        }
        values.push_back({index + 1, std::move(label)});
      }
      return choices(0, "Automatic", std::move(values));
    }
    case BARCODE_AZTEC:
    case BARCODE_HIBC_AZTEC: {
      constexpr std::array<int, 36> sizes{15, 19, 23, 27, 19, 23, 27, 31, 37, 41, 45, 49,
          53, 57, 61, 67, 71, 75, 79, 83, 87, 91, 95, 101, 105, 109, 113, 117, 121, 125, 131,
          135, 139, 143, 147, 151};
      std::vector<BarcodeOptionChoice> values;
      for (int index = 0; index < 36; ++index) {
        values.push_back({index + 1, square(sizes[index]) + (index < 4 ? " compact" : "")});
      }
      return choices(0, "Automatic", std::move(values));
    }
    case BARCODE_HANXIN: {
      std::vector<BarcodeOptionChoice> values;
      for (int version = 1; version <= 84; ++version) {
        values.push_back({version, square(21 + 2 * version)});
      }
      return choices(0, "Automatic", std::move(values));
    }
    case BARCODE_GRIDMATRIX: {
      std::vector<BarcodeOptionChoice> values;
      for (int version = 1; version <= 13; ++version) {
        values.push_back({version, square(6 + 12 * version)});
      }
      return choices(0, "Automatic", std::move(values));
    }
    case BARCODE_MAILMARK_2D:
      return choices(0, "Automatic", {{8, "Type 7 · 24 × 24"}, {10, "Type 9 · 32 × 32"},
          {30, "Type 29 · 16 × 48"}});
    case BARCODE_CODEONE:
      return choices(0, "Automatic", {{1, "A · 16 × 18"}, {2, "B · 22 × 22"}, {3, "C · 28 × 32"},
          {4, "D · 40 × 42"}, {5, "E · 52 × 54"}, {6, "F · 70 × 76"}, {7, "G · 104 × 98"},
          {8, "H · 148 × 134"}, {9, "S · 8 rows, variable width"}, {10, "T · 16 rows, variable width"}});
    case BARCODE_PZN:
      return choices(0, {}, {{0, "PZN8"}, {1, "PZN7 (obsolete)"}});
    case BARCODE_MAXICODE: {
      std::vector<BarcodeOptionChoice> values;
      for (int version = 0; version <= 99; ++version) {
        values.push_back({version + 1, (version < 10 ? "0" : "") + std::to_string(version)});
      }
      return choices(0, "Default", std::move(values));
    }
    case BARCODE_VIN:
      return choices(0, {}, {{0, "None"}, {1, "Add import prefix I"}});
    case BARCODE_DAFT:
      return range(0, 50, 900);
    case BARCODE_DPD:
      return choices(0, {}, {{0, "Standard"}, {1, "Relabel"}});
    case BARCODE_CHANNEL:
      return numbered(0, "Automatic", 3, 8);
    case BARCODE_ULTRA:
      return choices(0, "Default", {{1, "Revision 1"}, {2, "Revision 2"}});
    default:
      return std::nullopt;
  }
}

std::optional<BarcodeOptionValues> mask(int type) {
  if (type == BARCODE_DOTCODE) {
    return choices(-1, "Automatic", {{0, "Mask 0"}, {1, "Mask 1"}, {2, "Mask 2"}, {3, "Mask 3"},
        {4, "Mask 0′"}, {5, "Mask 1′"}, {6, "Mask 2′"}, {7, "Mask 3′"}});
  }
  if (type == BARCODE_HANXIN) {
    return choices(-1, "Automatic", {{0, "Mask 0"}, {1, "Mask 1"}, {2, "Mask 2"}, {3, "Mask 3"}});
  }
  return std::nullopt;
}

std::optional<BarcodeOptionValues> rows(int type) {
  if (one_of(type, {BARCODE_PDF417, BARCODE_PDF417COMP, BARCODE_HIBC_PDF})) {
    return range(0, 3, 90);
  }
  if (one_of(type, {BARCODE_DBAR_EXPSTK, BARCODE_DBAR_EXPSTK_CC})) {
    return range(0, 2, 11);
  }
  return std::nullopt;
}

int integer(const BarcodeValue& value) {
  return static_cast<int>(std::get<double>(value));
}

}  // namespace

std::optional<BarcodeOptionValues> barcode_option_values(std::string_view id,
                                                         const BarcodeIntent& intent) {
  if (id == "primitive.barcode.encoding_mode") {
    return encoding_mode(intent.symbology);
  }
  if (id == "primitive.barcode.symbol_version") {
    return symbol_version(intent.symbology);
  }
  if (id == "primitive.barcode.mask") {
    return mask(intent.symbology);
  }
  if (id == "primitive.barcode.rows") {
    return rows(intent.symbology);
  }
  return std::nullopt;
}

bool barcode_option_accepts(const BarcodeOptionValues& values, int value) noexcept {
  if (!values.choices.empty()) {
    return std::ranges::any_of(values.choices, [&](const auto& choice) {
      return choice.value == value;
    });
  }
  return value == values.automatic || (value >= values.minimum && value <= values.maximum);
}

BarcodeIntent barcode_encoder_intent(const BarcodeIntent& authored) {
  static const BarcodeIntent defaults;
  auto result = authored;
  const auto* type = barcode_symbology(authored.symbology);
  for (const auto& property : barcode_properties()) {
    if (property.id == "primitive.barcode.segments") {
      continue;
    }
    if (!barcode_property_visible(property.id, authored)) {
      property.write(result, property.read(defaults));
      continue;
    }
    if (const auto values = barcode_option_values(property.id, authored)) {
      if (!barcode_option_accepts(*values, integer(property.read(authored)))) {
        property.write(result, static_cast<double>(values->automatic));
      }
    }
  }
  if (!barcode_property_visible("primitive.barcode.segments", authored)) {
    result.segments.clear();
  }
  std::erase_if(result.segments, [](const BarcodeSegment& segment) {
    return segment.text.empty();
  });
  if (result.input_mode == GS1_MODE && type && !barcode_supports_gs1(authored.symbology)) {
    result.input_mode = defaults.input_mode;
  }
  return result;
}

void change_barcode_symbology(BarcodeIntent& intent, int symbology) {
  static const BarcodeIntent defaults;
  if (intent.symbology == symbology) {
    return;
  }
  const auto previous = intent;
  intent.symbology = symbology;
  for (const auto id : {"primitive.barcode.encoding_mode", "primitive.barcode.symbol_version",
                        "primitive.barcode.mask", "primitive.barcode.rows"}) {
    const auto* property = barcode_property(id);
    const auto values = barcode_option_values(id, intent);
    const bool same_meaning = barcode_property_label(id, previous) == barcode_property_label(id, intent);
    const bool accepted = !values || barcode_option_accepts(*values, integer(property->read(intent)));
    // Hidden options keep their value: switching back restores them, and the
    // encoder ignores them meanwhile.
    if (barcode_property_visible(id, intent) && (!same_meaning || !accepted)) {
      property->write(intent, property->read(defaults));
    }
  }
  const auto* old_type = barcode_symbology(previous.symbology);
  const auto* new_type = barcode_symbology(symbology);
  if (!new_type) {
    return;
  }
  const bool unedited_content = previous.content.empty() || previous.content == defaults.content ||
      (old_type && previous.content == old_type->example);
  if (unedited_content) {
    intent.content = std::string(new_type->example);
  }
  const bool unedited_primary = previous.primary.empty() ||
      (old_type && previous.primary == old_type->example_primary);
  if (unedited_primary) {
    intent.primary = std::string(new_type->example_primary);
  }
}

bool barcode_fixed_ratio(const BarcodeIntent& intent) noexcept {
  const auto* type = barcode_symbology(intent.symbology);
  return type && (type->capabilities & ZINT_CAP_FIXED_RATIO) != 0;
}

bool barcode_supports_gs1(int symbology) noexcept {
  const auto* type = barcode_symbology(symbology);
  return type && (type->capabilities & ZINT_CAP_GS1) != 0;
}

}  // namespace vecto::core
