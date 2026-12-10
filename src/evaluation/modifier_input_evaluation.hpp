#pragma once

#include "vecto/core/evaluator.hpp"
#include "vecto/core/modifier_input.hpp"

#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

namespace vecto::core {

// The Unaffected output: parts a modifier's Input left unchanged. While the
// modifier runs it also marks the unselected points or contours of partly
// selected paths; it is removed afterwards unless the output is published.
inline constexpr std::string_view kUnaffectedOutput = "generated/unaffected";

// How a modifier reads membership (docs/features/fields-effectors.md, Object Input).
enum class InputUnit : std::uint8_t {
  point,          // marks unselected points (deformers, Rounding, Transform Per Point)
  contour,        // marks unselected contours
  // Transform's rigid modes: points when an enabled row names a point set
  // (selection_marks_points), otherwise contours.
  contour_or_points,
  split_contour,  // processes selected contours; unselected ones return as residual paths (Path Offset)
  // Point-level readers (generate_input_reads_points): points when an enabled row
  // names a point set, otherwise split_contour.
  split_contour_or_points,
};

// A modifier's Input resolved against the sets that reach it in one evaluation.
class InputRestriction final {
 public:
  // Empty when no row is enabled or the owner has no Input.
  [[nodiscard]] static std::optional<InputRestriction> compile(const Document& document, const Uuid& modifier,
                                                               std::span<const DrawItem> items);
  // The rows resolved against `present` sets only (a Selection Set Field reads the document's).
  [[nodiscard]] static InputRestriction compile_rows(const Document& document, const Uuid& owner,
                                                     const ModifierInput& input, std::span<const SelectionSetRef> present);
  // Membership of a site holding the sets `contains` reports.
  template <class Contains>
  [[nodiscard]] bool member(Contains&& contains) const {
    std::vector<std::uint8_t> rows(rows_.size());
    for (std::size_t index = 0; index < rows_.size(); ++index)
      rows[index] = std::ranges::any_of(rows_[index].sets, contains);
    return combine(rows);
  }
  [[nodiscard]] bool empty() const noexcept { return rows_.empty(); }
  // Whether a row matched a point set (selection_marks_points).
  [[nodiscard]] bool names_point_sets() const noexcept {
    return std::ranges::any_of(rows_, [](const Row& row) {
      return std::ranges::any_of(row.sets, [](const SelectionSetRef& ref) { return selection_marks_points(ref.key); });
    });
  }
  // Per element of `path`: 1 where its endpoint is selected. `item_sets` select the whole item.
  [[nodiscard]] std::vector<std::uint8_t> elements(const CanonicalPath& path,
                                                   std::span<const SelectionSetRef> item_sets) const;
  // Membership of an item without a path.
  [[nodiscard]] bool item(std::span<const SelectionSetRef> item_sets) const;
  // Per element: 1 where its contour is selected, from an element mask: by Contour
  // Match, or by any member point.
  [[nodiscard]] std::vector<std::uint8_t> contours(const CanonicalPath& path, const std::vector<std::uint8_t>& elements,
                                                   bool any_point = false) const;
  [[nodiscard]] const Uuid& owner() const noexcept { return owner_; }
  [[nodiscard]] InputUnselected unselected() const noexcept { return unselected_; }
  [[nodiscard]] bool publishes_unaffected() const noexcept { return publish_; }
  [[nodiscard]] SelectionSetRef marker() const { return {owner_, std::string(kUnaffectedOutput)}; }

 private:
  struct Row final {
    InputOperation operation{};
    bool invert{};
    std::vector<SelectionSetRef> sets;
  };
  [[nodiscard]] bool combine(std::span<const std::uint8_t> row_members) const noexcept;
  Uuid owner_;
  std::vector<Row> rows_;
  bool start_full_{};
  InputUnselected unselected_{};
  InputContourMatch contour_match_{};
  bool publish_{};
};

// Whether `element` of a path is marked Unaffected by `owner`.
[[nodiscard]] bool input_unaffected(const CanonicalPath& path, const Uuid& owner, std::size_t element);

// The input a restricted modifier processes: selected items and parts, plus, for
// split_contour, each processed item's unselected contours (item-local; null when none).
struct RestrictedInput final {
  std::vector<DrawItem> items;
  std::vector<std::shared_ptr<const CanonicalPath>> residual;
};

// Partitions `items`, runs `apply(RestrictedInput&&)` on the selected parts and
// returns its output with the unselected items (Keep) in their input order.
// Without an active Input, `apply` receives every item unchanged.
template <class Apply>
std::vector<DrawItem> with_modifier_input(const Document& document, const Uuid& modifier, InputUnit unit,
                                          std::vector<DrawItem> items, Apply&& apply);

// Appends `extra`'s contours to `path`, with their sets and sources.
void append_contours(CanonicalPath& path, const CanonicalPath& extra);

// What a split_contour reader returns when it shows its source instead (a warning):
// its input items with their unselected contours back. With `processed` false (a
// valid empty result), only the unselected contours, as items of their sources.
[[nodiscard]] std::vector<DrawItem> restore_residual(std::vector<DrawItem> items,
    std::span<const std::shared_ptr<const CanonicalPath>> residual, bool processed = true);

namespace input_detail {
struct Partition final {
  RestrictedInput input;
  // Input positions of the processed items.
  std::vector<std::size_t> processed_at;
  // Unselected whole items and their input positions.
  std::vector<std::pair<std::size_t, DrawItem>> unaffected;
};
[[nodiscard]] Partition partition(const InputRestriction& restriction, InputUnit unit, std::vector<DrawItem> items);
[[nodiscard]] std::vector<DrawItem> finish(const InputRestriction& restriction, const std::vector<std::size_t>& processed_at,
                                           std::vector<DrawItem> output,
                                           std::vector<std::pair<std::size_t, DrawItem>> unaffected);
}  // namespace input_detail

template <class Apply>
std::vector<DrawItem> with_modifier_input(const Document& document, const Uuid& modifier, InputUnit unit,
                                          std::vector<DrawItem> items, Apply&& apply) {
  const auto restriction = InputRestriction::compile(document, modifier, items);
  if (!restriction) return apply(RestrictedInput{std::move(items), {}});
  if (unit == InputUnit::contour_or_points)
    unit = restriction->names_point_sets() ? InputUnit::point : InputUnit::contour;
  if (unit == InputUnit::split_contour_or_points)
    unit = restriction->names_point_sets() ? InputUnit::point : InputUnit::split_contour;
  auto parts = input_detail::partition(*restriction, unit, std::move(items));
  auto output = parts.processed_at.empty() ? std::vector<DrawItem>{} : apply(std::move(parts.input));
  return input_detail::finish(*restriction, parts.processed_at, std::move(output), std::move(parts.unaffected));
}

}  // namespace vecto::core
