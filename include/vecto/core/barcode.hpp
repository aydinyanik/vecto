#pragma once

#include "vecto/core/color.hpp"

#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace vecto::core {

struct BarcodeSymbology final {
  int id;
  std::string_view name;
  std::string_view label;
  unsigned capabilities;
  std::string_view category;
  std::string_view format;
  std::string_view example;
  std::string_view example_primary;
};
[[nodiscard]] std::span<const BarcodeSymbology> barcode_symbologies() noexcept;
[[nodiscard]] const BarcodeSymbology* barcode_symbology(int id) noexcept;

struct BarcodeHeightRange final {
  double minimum{0.5};
  double maximum{2000.0};
  double default_height{50.0};
  bool resolved{};
};

struct BarcodeSegment final {
  std::string text;
  int eci{};
  friend bool operator==(const BarcodeSegment&, const BarcodeSegment&) = default;
};

// Authored data only. No Zint allocation or library handle belongs in a document.
struct BarcodeIntent final {
  std::string content{"Vecto"};
  int symbology{20};
  double module_size{2.0};
  double height{50.0};
  int input_mode{1};
  int eci{};
  bool escapes{};
  bool extra_escapes{};
  bool height_per_row{};
  bool gs_separator{};
  bool gs1_parentheses{};
  bool gs1_no_check{};
  bool reader_initialization{};
  bool compliant_height{true};
  bool fast{};
  std::string primary;
  int encoding_mode{-1};
  int symbol_version{};
  int separator_height{};
  int rows{};
  int data_matrix_shape{};
  bool iso144{};
  bool full_multibyte{};
  int mask{-1};
  bool ultra_compression{};
  int whitespace_width{};
  int whitespace_height{};
  int quiet_zones{1};
  int border{};
  int border_width{};
  bool background_enabled{true};
  Color background{255, 255, 255, 255};
  bool show_text{true};
  bool small_text{};
  bool bold_text{};
  double text_gap{1.0};
  double guard_descent{5.0};
  bool guard_whitespace{};
  bool dots{};
  double dot_size{0.8};
  int append_count{};
  int append_index{1};
  std::string append_id;
  std::vector<BarcodeSegment> segments;
  friend bool operator==(const BarcodeIntent&, const BarcodeIntent&) = default;
};

// Immutable, shared source values keep undo snapshots cheap. Writers replace the
// whole value, so editing a copy never mutates another document or sampled frame.
class BarcodeSettings final {
 public:
  [[nodiscard]] const BarcodeIntent& read() const noexcept;
  void assign(BarcodeIntent value);
  [[nodiscard]] bool allocated() const noexcept { return bool(value_); }
  friend bool operator==(const BarcodeSettings& a, const BarcodeSettings& b);

 private:
  std::shared_ptr<const BarcodeIntent> value_;
};

// Reads the pinned encoder's constraints for this payload, with a small runtime-owned cache.
[[nodiscard]] BarcodeHeightRange barcode_height_range(const BarcodeIntent& intent) noexcept;
[[nodiscard]] double barcode_effective_height(const BarcodeIntent& intent) noexcept;

using BarcodeValue = std::variant<double, bool, std::string, Color>;
struct BarcodeProperty final {
  std::string_view id;
  std::string_view label;
  std::string_view group;
  std::string_view help;
  double minimum{};
  double maximum{};
  double step{1.0};
  bool discrete{};
  std::string_view choices;
  BarcodeValue (*read)(const BarcodeIntent&);
  void (*write)(BarcodeIntent&, const BarcodeValue&);
};

[[nodiscard]] std::span<const BarcodeProperty> barcode_properties() noexcept;
[[nodiscard]] const BarcodeProperty* barcode_property(std::string_view id) noexcept;
[[nodiscard]] bool valid_barcode_value(const BarcodeProperty&, const BarcodeValue&) noexcept;
[[nodiscard]] bool valid_barcode_intent(const BarcodeIntent&) noexcept;
[[nodiscard]] bool barcode_property_visible(std::string_view id, const BarcodeIntent&) noexcept;
[[nodiscard]] std::string_view barcode_property_label(std::string_view id, const BarcodeIntent&) noexcept;
[[nodiscard]] std::string barcode_segments_json(const BarcodeIntent&);
[[nodiscard]] bool set_barcode_segments(BarcodeIntent&, std::string_view json, std::string& error);

}  // namespace vecto::core
