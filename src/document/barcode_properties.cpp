#include "vecto/core/barcode.hpp"
#include "vecto/core/document_algorithms.hpp"

#include <algorithm>
#include <cmath>
#include <type_traits>
#include <stdexcept>

namespace vecto::core {
namespace {

template<auto Member>
BarcodeValue read(const BarcodeIntent& intent) {
  using T = std::remove_cvref_t<decltype(intent.*Member)>;
  if constexpr (std::is_same_v<T, int>) {
    return static_cast<double>(intent.*Member);
  } else {
    return intent.*Member;
  }
}

template<auto Member>
void write(BarcodeIntent& intent, const BarcodeValue& value) {
  using T = std::remove_cvref_t<decltype(intent.*Member)>;
  if constexpr (std::is_same_v<T, int>) {
    intent.*Member = static_cast<int>(std::get<double>(value));
  } else {
    intent.*Member = std::get<T>(value);
  }
}

#define PROPERTY(member, label, group, help, low, high, step, discrete, choices) \
  BarcodeProperty{"primitive.barcode." #member, label, group, help, low, high, step, discrete, choices, \
      read<&BarcodeIntent::member>, write<&BarcodeIntent::member>}

const BarcodeProperty properties[]{
    PROPERTY(content, "Content", "Content", "Data encoded by the selected symbology. Invalid content remains editable and produces a diagnostic instead of a substitute barcode.", 0, 0, 1, false, ""),
    {"primitive.barcode.segments", "Additional Segments", "Content",
        "Ordered additional payload segments, each with its own ECI. Content is the first segment. Segment-list edits are not animated.",
        0, 0, 1, false, "",
        [](const BarcodeIntent& intent) -> BarcodeValue { return barcode_segments_json(intent); },
        [](BarcodeIntent& intent, const BarcodeValue& value) {
          std::string error;
          if (!set_barcode_segments(intent, std::get<std::string>(value), error)) {
            throw std::runtime_error(error);
          }
        }},
    PROPERTY(primary, "Primary Message", "Content", "Linear-component data for composite symbols, or the postcode, country and service message for MaxiCode modes 2 and 3.", 0, 0, 1, false, ""),
    PROPERTY(symbology, "Symbology", "Symbology", "Barcode standard used to encode the content. Each standard accepts its own content and encoding options.", 1, 149, 1, true, ""),
    PROPERTY(encoding_mode, "Encoding Mode", "Symbology", "Error-correction level, MaxiCode mode, composite component or row count, depending on the symbology. Each type lists only the values its standard accepts; Automatic lets the encoder choose.", -1, 200, 1, true, ""),
    PROPERTY(symbol_version, "Symbol Version", "Symbology", "Symbol size, column count, check-digit policy or add-on gap, depending on the symbology. Each type lists only the values its standard accepts; Automatic or Default uses the encoder's choice.", 0, 1000, 1, true, ""),
    PROPERTY(separator_height, "Row Separator", "Symbology", "Thickness of separator bars between stacked rows, in modules. Zero uses the standard default.", 0, 4, 1, true, ""),
    PROPERTY(rows, "Rows", "Symbology", "Requested row count for PDF417 (3 to 90), or maximum row count for stacked DataBar Expanded (2 to 11). Zero selects automatically.", 0, 90, 1, true, ""),
    PROPERTY(data_matrix_shape, "Symbol Shape", "Symbology", "Restrict automatic Data Matrix sizing to squares, or allow the extended rectangular DMRE sizes.", 0, 2, 1, true, "Automatic|Square|Allow DMRE"),
    PROPERTY(iso144, "ISO 144×144 Ordering", "Symbology", "Use ISO error-correction ordering for 144×144 Data Matrix rather than the widely used de facto ordering.", 0, 0, 1, false, ""),
    PROPERTY(full_multibyte, "Full Multibyte Compression", "Symbology", "Allow Kanji or Hanzi compression for Latin-1 and binary content. Reader support depends on the barcode standard.", 0, 0, 1, false, ""),
    PROPERTY(mask, "Mask", "Symbology", "Masking pattern for DotCode (0 to 3 and the primed 0′ to 3′) or Han Xin (0 to 3). Automatic lets the encoder pick the pattern that scans best.", -1, 7, 1, true, ""),
    PROPERTY(ultra_compression, "Ultracode Compression", "Symbology", "Enable Zint's experimental Ultracode data compression.", 0, 0, 1, false, ""),
    PROPERTY(module_size, "Module Size", "Dimensions", "Width of one barcode module in document units. Scales vector geometry uniformly, including quiet zones and text.", 0.01, 10000, 1, false, ""),
    PROPERTY(height, "Bar Height", "Dimensions", "Bar height in modules, constrained to the current content and standard. Zero uses the standard's default height. Matrix symbols use Module Size only; Shape mode edits module size and bar height.", 0, 2000, 1, false, ""),
    PROPERTY(compliant_height, "Standard Height Limits", "Dimensions", "Constrain bar height to the standard's valid range for the current content. Disable only for intentionally nonstandard artwork.", 0, 0, 1, false, ""),
    PROPERTY(whitespace_width, "Horizontal Margin", "Dimensions", "Additional clear space at the left and right edges, in modules.", 0, 1000, 1, true, ""),
    PROPERTY(whitespace_height, "Vertical Margin", "Dimensions", "Additional clear space above and below the symbol, in modules.", 0, 1000, 1, true, ""),
    PROPERTY(quiet_zones, "Quiet Zones", "Dimensions", "Reserve the standard's clear scanning margins, use its default, or explicitly omit them.", 0, 2, 1, true, "Default|Include|Omit"),
    PROPERTY(border, "Border", "Appearance", "Add boundary bars around the symbol. Border Width controls their thickness.", 0, 3, 1, true, "None|Box|Top and Bottom|Top"),
    PROPERTY(border_width, "Border Width", "Appearance", "Thickness of boundary bars, in modules. Zero uses the encoder's default where a symbology requires binding bars.", 0, 1000, 1, true, ""),
    PROPERTY(background_enabled, "Background", "Appearance", "Include a background rectangle covering the symbol and its quiet zones. Disable for transparent artwork.", 0, 0, 1, false, ""),
    PROPERTY(background, "Background Color", "Appearance", "Color behind the bars, readable text and quiet zones. Foreground bars use the object's normal Fill appearance.", 0, 0, 1, false, ""),
    PROPERTY(dots, "Dot Modules", "Appearance", "Render modules as circular vector shapes where the symbology supports dot rendering.", 0, 0, 1, false, ""),
    PROPERTY(dot_size, "Dot Diameter", "Appearance", "Diameter of a dot as a fraction of module width. Applies to DotCode and dot-module rendering.", 0.01, 20, 0.01, false, ""),
    PROPERTY(show_text, "Human-readable Text", "Text", "Include the encoder's readable text as vector outlines for symbologies that support it.", 0, 0, 1, false, ""),
    PROPERTY(small_text, "Small Text", "Text", "Use the encoder's smaller readable-text size.", 0, 0, 1, false, ""),
    PROPERTY(bold_text, "Bold Text", "Text", "Use bold readable-text outlines where supported.", 0, 0, 1, false, ""),
    PROPERTY(text_gap, "Text Gap", "Text", "Distance between the bars and readable text, in modules. Negative values move text towards the bars.", -5, 10, 0.1, false, ""),
    PROPERTY(guard_descent, "Guard Descent", "Text", "Extension of EAN/UPC guard bars below the ordinary bars, in modules (0 to 20).", 0, 20, 1, false, ""),
    PROPERTY(guard_whitespace, "Quiet-zone Indicators", "Text", "Include EAN/UPC quiet-zone indicator characters beside the readable text.", 0, 0, 1, false, ""),
    PROPERTY(input_mode, "Input Mode", "Encoding", "Interpret input as bytes, Unicode text, or GS1 application-identifier data.", 0, 2, 1, true, "Bytes|Unicode|GS1"),
    PROPERTY(eci, "Character Encoding (ECI)", "Encoding", "Extended Channel Interpretation identifier. Zero lets the encoder choose an appropriate character encoding.", 0, 999999, 1, true, ""),
    PROPERTY(escapes, "Process Escapes", "Encoding", "Interpret Zint backslash escape sequences in the content, including encoded byte values.", 0, 0, 1, false, ""),
    PROPERTY(extra_escapes, "Code-set Escapes", "Encoding", "Interpret Code 128 code-set selection escapes in addition to ordinary escape sequences.", 0, 0, 1, false, ""),
    PROPERTY(height_per_row, "Height per Row", "Encoding", "Interpret Bar Height as the height of each row rather than the total symbol height.", 0, 0, 1, false, ""),
    PROPERTY(gs_separator, "GS Separators", "Encoding", "Encode ASCII Group Separator instead of FNC1 for GS1 Data Matrix separators.", 0, 0, 1, false, ""),
    PROPERTY(gs1_parentheses, "Parenthesized GS1 Identifiers", "Encoding", "Read GS1 application identifiers in parentheses rather than square brackets.", 0, 0, 1, false, ""),
    PROPERTY(gs1_no_check, "Skip GS1 Content Checks", "Encoding", "Disable GS1 application-identifier content validation. This does not make invalid GS1 data standards-compliant.", 0, 0, 1, false, ""),
    PROPERTY(reader_initialization, "Reader Initialization", "Encoding", "Mark supported symbols as scanner initialization data rather than ordinary payload.", 0, 0, 1, false, ""),
    PROPERTY(fast, "Fast Encoding", "Encoding", "Prefer faster encoding over optimal compaction for supported symbologies.", 0, 0, 1, false, ""),
    PROPERTY(append_count, "Sequence Count", "Structured Append", "Total number of symbols in a structured-append sequence. Zero disables structured append; enabled sequences contain at least two symbols.", 0, 99999, 1, true, ""),
    PROPERTY(append_index, "Sequence Index", "Structured Append", "One-based position of this symbol within its structured-append sequence.", 1, 99999, 1, true, ""),
    PROPERTY(append_id, "Sequence ID", "Structured Append", "Identifier shared by symbols in the same structured-append sequence. Format and capacity depend on the symbology.", 0, 0, 1, false, ""),
};
#undef PROPERTY

}  // namespace

const BarcodeIntent& BarcodeSettings::read() const noexcept {
  static const BarcodeIntent defaults;
  return value_ ? *value_ : defaults;
}

void BarcodeSettings::assign(BarcodeIntent value) {
  value_ = std::make_shared<const BarcodeIntent>(std::move(value));
}

bool operator==(const BarcodeSettings& a, const BarcodeSettings& b) {
  return a.value_ == b.value_ || a.read() == b.read();
}

std::span<const BarcodeProperty> barcode_properties() noexcept {
  return properties;
}

const BarcodeProperty* barcode_property(std::string_view id) noexcept {
  const auto found = std::ranges::find(properties, id, &BarcodeProperty::id);
  return found == std::end(properties) ? nullptr : found;
}

bool valid_barcode_value(const BarcodeProperty& property, const BarcodeValue& value) noexcept {
  static const BarcodeIntent defaults;
  if (value.index() != property.read(defaults).index()) {
    return false;
  }
  if (const auto* number = std::get_if<double>(&value)) {
    if (property.id == "primitive.barcode.symbology" &&
        (!std::isfinite(*number) || *number < 1 || *number > 149 ||
         !barcode_symbology(static_cast<int>(*number)))) {
      return false;
    }
    return std::isfinite(*number) && *number >= property.minimum && *number <= property.maximum &&
        (!property.discrete || std::floor(*number) == *number);
  }
  if (const auto* text = std::get_if<std::string>(&value)) {
    if (property.id == "primitive.barcode.segments") {
      try {
        BarcodeIntent candidate;
        std::string error;
        return set_barcode_segments(candidate, *text, error);
      } catch (...) {
        // Parsing allocates; an exhausted allocator rejects the value instead of terminating.
        return false;
      }
    }
    return text->size() <= 17400 && text->find('\0') == std::string::npos && valid_utf8(*text);
  }
  if (const auto* color = std::get_if<Color>(&value)) {
    return valid_color(*color);
  }
  return true;
}

bool valid_barcode_intent(const BarcodeIntent& intent) noexcept {
  std::size_t bytes = 0;
  if (intent.segments.size() > 255) {
    return false;
  }
  for (const auto& segment : intent.segments) {
    bytes += segment.text.size();
    if (bytes > 17400 || segment.eci < 0 || segment.eci > 999999 ||
        segment.text.find('\0') != std::string::npos || !valid_utf8(segment.text)) {
      return false;
    }
  }
  return std::ranges::all_of(properties, [&](const auto& property) {
    return property.id == "primitive.barcode.segments" || valid_barcode_value(property, property.read(intent));
  });
}

}  // namespace vecto::core
