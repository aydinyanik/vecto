#pragma once

#include "vecto/core/document_value_types.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <unordered_map>
#include <vector>

namespace vecto::geometry {

struct HashGridCell final {
  std::int64_t x{}, y{};
  friend bool operator==(HashGridCell, HashGridCell) = default;
};

struct HashGridCellHash final {
  std::size_t operator()(HashGridCell c) const noexcept {
    const auto x = static_cast<std::uint64_t>(c.x), y = static_cast<std::uint64_t>(c.y);
    return static_cast<std::size_t>(x * 0x9e3779b97f4a7c15ULL ^ y * 0xbf58476d1ce4e5b9ULL);
  }
};

// Uniform hash grid of point indices. Callers own the cell size policy and the
// neighborhood walk; buckets keep insertion order.
class SpatialHashGrid final {
 public:
  explicit SpatialHashGrid(double cell_size) noexcept : size_(cell_size) {}
  [[nodiscard]] HashGridCell cell(core::Point p) const noexcept {
    return {static_cast<std::int64_t>(std::floor(p.x / size_)),
            static_cast<std::int64_t>(std::floor(p.y / size_))};
  }
  void reserve(std::size_t cells) { cells_.reserve(cells); }
  // Returns the occupancy of the receiving bucket after insertion.
  std::size_t insert(core::Point p, std::size_t index) {
    auto& bucket = cells_[cell(p)];
    bucket.push_back(index);
    return bucket.size();
  }
  [[nodiscard]] const std::vector<std::size_t>* bucket(HashGridCell c) const {
    const auto found = cells_.find(c);
    return found == cells_.end() ? nullptr : &found->second;
  }

 private:
  double size_;
  std::unordered_map<HashGridCell, std::vector<std::size_t>, HashGridCellHash> cells_;
};

}  // namespace vecto::geometry
