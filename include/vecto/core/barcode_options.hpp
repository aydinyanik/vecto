#pragma once

#include "vecto/core/barcode.hpp"

#include <optional>
#include <string>
#include <string_view>
#include <vector>

// Symbology-aware Barcode option rules, kept apart from barcode.hpp so only their
// users rebuild when these rules change.
namespace vecto::core {
// Symbology-specific values for Encoding Mode, Symbol Version, Mask and Rows.
// A non-empty choice list is the complete set of accepted values. Otherwise any
// whole number in [minimum, maximum] is accepted, plus `automatic`.
struct BarcodeOptionChoice final {
  int value;
  std::string label;
};
struct BarcodeOptionValues final {
  int automatic{};
  double minimum{};
  double maximum{};
  std::vector<BarcodeOptionChoice> choices;
};
[[nodiscard]] std::optional<BarcodeOptionValues> barcode_option_values(std::string_view id,
                                                                       const BarcodeIntent&);
[[nodiscard]] bool barcode_option_accepts(const BarcodeOptionValues&, int value) noexcept;

// Settings the current symbology does not use return to their defaults, so a
// hidden value can never make the encoder refuse a symbol. Empty additional
// segments are omitted until they receive text. The authored intent is unchanged.
[[nodiscard]] BarcodeIntent barcode_encoder_intent(const BarcodeIntent&);

// A deliberate symbology change: options whose meaning differs reset to their
// defaults, and unedited content (the default or the previous type's example)
// becomes the new type's example. Sampled animation values never use this.
void change_barcode_symbology(BarcodeIntent&, int symbology);

[[nodiscard]] bool barcode_fixed_ratio(const BarcodeIntent&) noexcept;

// Clamps a nonzero Bar Height into the standard's limits for this intent's
// payload and settings. Zero (automatic) and unresolved limits are left alone.
void fit_barcode_height(BarcodeIntent&) noexcept;
[[nodiscard]] bool barcode_supports_gs1(int symbology) noexcept;

// The encoder's refusal or warning for this intent, empty when it encodes
// cleanly. Shares the bounded geometry cache, so repeated inspector reads are free.
[[nodiscard]] std::string barcode_diagnostic(const BarcodeIntent&) noexcept;

}  // namespace vecto::core
