#pragma once
#include "vecto/core/document_value_types.hpp"
#include <cstdint>

namespace vecto::core {
// Editor-thread preconditions, including restoration lineage (revisions can repeat after Undo).
struct AutomationState final {
  Uuid document, artboard;
  std::uint64_t session{}, restoration{}, revision{}, history{}, selection{};
  std::int32_t frame{};
  bool auto_key{};
  friend bool operator==(const AutomationState&, const AutomationState&) = default;
};

}
