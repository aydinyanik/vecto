#pragma once

#include "vecto/core/document_value_types.hpp"
#include <span>
#include <optional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace vecto::core { struct CanonicalPath; }
namespace vecto::application {
namespace pdf { struct PagePlan; }

// All dimensions below are physical PDF points (72/inch), top-left, y down.
enum class PrintScale { actual, shrink, fit, custom };
enum class PrintSides { one_sided, long_edge, short_edge };
struct PrintMedia final {
  std::string id;
  double width{595.275590551}, height{841.88976378};
  double left{}, top{}, right{}, bottom{};
  friend bool operator==(const PrintMedia&, const PrintMedia&) = default;
};
struct PrintSettings final {
  PrintMedia media;
  bool landscape{};
  std::string media_source{"auto"};
  std::string media_type{"auto"};
  PrintScale scaling{PrintScale::shrink};
  double percent{100};
  unsigned copies{1};
  bool collate{true};
  bool reverse_order{};
  PrintSides sides{PrintSides::one_sided};
  bool booklet{}, right_binding{}, paired_cards{};
  bool poster{};
  double poster_overlap{14.173228346};
  std::vector<unsigned> poster_tiles; // One-based resolved tiles; empty selects all.
  unsigned signature_pages{16};
  double creep{}; // Physical inward displacement at the innermost nested sheet.
  bool auto_rotate{true};
  unsigned rows{1}, columns{1};
  double gap_x{}, gap_y{}, margin{}, offset_x{}, offset_y{};
  double bleed{};
  bool trim_marks{};
  double mark_offset{5.669291339}, mark_length{8.503937008}, mark_width{0.25};
};
struct PrintPage final {
  std::string artboard;
  double width{}, height{};
};
struct PrintPlacement final {
  PrintPage source;
  PrintMedia media;
  core::AffineTransform page_to_sheet;
  double scale{1};
  bool rotated{}, clipped{};
  unsigned sheet_index{};
  unsigned source_index{}, signature_index{};
  bool blank{};
  double content_offset_x{}; // Source-local displacement; trim and marks stay fixed.
  unsigned tile_number{}, tile_count{}, tile_row{}, tile_column{}, tile_rows{}, tile_columns{};
  core::Rect tile_window;
  std::string tile_label;
  std::shared_ptr<const core::CanonicalPath> label_path;
  core::Point label_origin;
  core::Rect cell;
  double bleed{};
  bool trim_marks{};
  double mark_offset{}, mark_length{}, mark_width{};
};
struct PrintMark final { core::Point from, to; };
std::vector<PrintMark> print_trim_marks(const PrintPlacement&);

// Pure geometry planning; the delivery path applies copies to resolved sheets.
std::vector<PrintPlacement> plan_print(std::span<const PrintPage>, const PrintSettings&);
// Map a delivered page to a whole planned sheet, preserving its grid cell order.
unsigned print_sheet_index(unsigned page, unsigned sheets, unsigned copies,
                           bool collate = true, bool reverse_order = false);
// Two-sided sets end on a back, including an explicit blank for odd side counts.
unsigned print_side_count(unsigned source_sides, PrintSides);
std::string_view print_sides_name(PrintSides);
std::optional<unsigned> print_side_index(unsigned delivered, unsigned source_sides,
    unsigned copies, bool collate, bool reverse_order, PrintSides);
// Uses the same placement as the preview; never changes authored geometry.
void place_print_page(pdf::PagePlan&, const PrintPlacement&);
}  // namespace vecto::application
