#pragma once
// Link to Data Source (docs/features/data-sources.md 8.1-8.4), the companion of Link to Track
// (track_link.hpp): a Link Property graph tag (property_link.hpp, preset "link") whose read
// stage is a Data Table node:
//
//   Data Table ─(output for the target's type)─[Curve Map when Remap is on]──────────→ Write
//   Data Table ─Text→ Text to Choice ─Index/Name─────────────────────────────────────→ Write (choices)
//   Data Table ─File→ Write (Image Source, 6.4; an empty cell shows the authored image)
//   Read · Animated (the property's incoming value) ─→ Empty Number / Empty Text / Fallback
//
// The conversions of section 6 happen in the node. Remap is off by default so live values are
// never clamped. The incoming value feeds the fallbacks, so a cell that is missing or does not
// convert keeps the authored value.
#include "vecto/core/graph_data_cell.hpp"
#include "vecto/core/property_link.hpp"

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace vecto::core {

class DataTable;

enum class DataRowMode : std::uint8_t { index, key, path };
enum class DataLinkTargetKind : std::uint8_t { number, integer, boolean, choice, color, text, file };
[[nodiscard]] std::string_view data_link_target_kind_name(DataLinkTargetKind) noexcept;

// The settings the picker (or the Node FX flyout) sets on a link's Data Table node.
struct DataLinkSettings final {
  Uuid source;
  GraphDataColumn column;
  DataRowMode row_by{DataRowMode::index};
  double row{};  // Row Index, 0 = the first data row.
  GraphDataColumn key_column;
  std::string key;
  std::string path;  // Row by Path: one value of a JSON source (4.5); the column is not used.
  bool interpolate{};
  bool factorize{};
  bool remap{};  // Number/Integer targets: insert a Curve Map.
  friend bool operator==(const DataLinkSettings&, const DataLinkSettings&) = default;
};

// A property a data link may drive: Number, Integer, a Vec2D component, Boolean, a choice
// (enum), Color, String, Text Content or Image Source. A whole Vec2D is not a target (link each component).
struct DataLinkTarget final {
  GraphWriteProperty property;
  DataLinkTargetKind kind{DataLinkTargetKind::number};
  std::vector<GraphChoice> choices;  // Choice targets.
  bool choice_index{};               // The choice is stored as its integer index (else its value).
};
[[nodiscard]] std::optional<DataLinkTarget> data_link_target(const Document&, const Uuid& owner, std::string_view property);

// Whether `tag` is a Link Property tag in the data form (it holds a Data Table node).
[[nodiscard]] bool data_link_tag(const NodeGraphTag&) noexcept;
// A new data link on `owner` driving `property` with `settings`. `table` (optional) gives the
// column's number range for a Remap Curve Map's identity range.
[[nodiscard]] std::optional<NodeGraphTag> make_data_link(const Document&, const Uuid& owner, std::string_view property,
    const DataLinkSettings&, const DataTable* table = nullptr);
// Rebuilds `tag` for `link` (property_link.hpp build_property_link delegates here), keeping
// the Data Table, Text to Choice, Curve Map and Write identities and their settings and keys.
[[nodiscard]] bool build_data_link(const Document&, const Uuid& owner, const PropertyLink&, NodeGraphTag&);
// Parses a data link (property_link delegates here); nullopt when it was rewired by hand.
[[nodiscard]] std::optional<PropertyLink> parse_data_link(const Document&, const Uuid& owner, const NodeGraphTag&);

// The Data Table settings of a parsed link (the base values of its sockets).
[[nodiscard]] std::optional<DataLinkSettings> data_link_settings(const NodeGraphTag&, const PropertyLink&);
// Writes `settings` into the link's Data Table node (structural fields and socket base values).
// Remap changes need build_data_link (they add or remove the Curve Map).
[[nodiscard]] bool set_data_link_settings(NodeGraphTag&, const PropertyLink&, const DataLinkSettings&);

// Animation addresses of the link's animated Data Table sockets (8.4).
struct DataLinkAddresses final {
  AnimationPropertyAddress row_by, row_index, interpolate, key, empty_text, empty_number;
};
[[nodiscard]] DataLinkAddresses data_link_addresses(const NodeGraphRef&, const PropertyLink&);
// The address of one Data Table socket of `node` in graph `ref`.
[[nodiscard]] AnimationPropertyAddress data_table_socket_address(const NodeGraphRef&, const Uuid& node,
                                                                 std::string_view socket);

// "First row is header" toggled on `source` (8.4): keeps every Data Table reading it on the same
// cells. Row Index values (base and keys) shift by one and column titles fill from, or clear to,
// the first row. `before`/`after` are the source's tables parsed with the old/new setting.
// Edits graphs only; the caller sets the source's header in the same undo step.
[[nodiscard]] bool retarget_data_header(Document&, const Uuid& source, const DataTable& before, const DataTable& after);

}  // namespace vecto::core
