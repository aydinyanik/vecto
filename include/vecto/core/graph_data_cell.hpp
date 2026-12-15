#pragma once
// Structural settings of the Data Table and Text to Choice nodes (docs/features/data-sources.md
// 8.3, 8.4). Set by a command or the link picker, never keyed: the Data Source a Data Table
// reads and its Column and Key Column, and the choice family a Text to Choice matches.

#include "vecto/core/document_value_types.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace vecto::core {

// A column by title and position: the title wins; the position is the fallback when the title
// is not found (the column moved or was renamed, and the node warns). -1 = no position.
struct GraphDataColumn final {
  std::string title;
  std::int32_t position{-1};
  friend bool operator==(const GraphDataColumn&, const GraphDataColumn&) = default;
};

struct GraphDataCell final {
  Uuid source;  // A document.data source; empty until picked.
  GraphDataColumn column;
  GraphDataColumn key_column;  // Row by Key.
  bool factorize{};            // Number reads each distinct value's first-seen order (6.1).
  friend bool operator==(const GraphDataCell&, const GraphDataCell&) = default;
};

// One choice of a Text to Choice node: the enum's saved value, shown label and the integer the
// property stores for it (its descriptor index).
struct GraphChoice final {
  std::string value, label;
  std::int64_t index{};
  friend bool operator==(const GraphChoice&, const GraphChoice&) = default;
};
inline constexpr std::size_t kGraphChoiceLimit = 4096;

}  // namespace vecto::core
