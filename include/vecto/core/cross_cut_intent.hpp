#pragma once

namespace vecto::core {

struct CrossCutIntent final {
  // Total crossing gap, or twice the clearance when trim_by_gap is enabled,
  // in modifier-local units.
  double gap_size{20.0};
  bool reverse_objects{};
  bool reverse_path{};
  bool trim_by_gap{};
  friend bool operator==(const CrossCutIntent&, const CrossCutIntent&) = default;
};

}  // namespace vecto::core
