#pragma once

#include "vecto/core/value_types.hpp"

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace vecto::geometry {

// One entry of a symmetric matrix; duplicates add up and either triangle may be given.
struct SparseEntry final {
  std::uint32_t row{}, column{};
  double value{};
};

// Sparse LDLᵀ factorization of a symmetric positive definite matrix whose unknowns
// sit at points in the plane (mesh vertices). Geometric nested dissection orders
// the unknowns, so a planar mesh factors with O(n log n) fill; solves are then
// two triangular sweeps. Factor once per matrix, solve per right-hand side.
class SparseLdlt final {
public:
  // `positions` gives each unknown's location for the ordering (several unknowns
  // may share one). False for an empty, mismatched or not positive definite matrix.
  [[nodiscard]] bool factor(std::size_t size, std::span<const SparseEntry> entries,
                            std::span<const core::Point> positions);
  // Solves in place; `values` has size() entries. Safe to call from several threads.
  void solve(std::span<double> values) const;
  // The same without allocating: `scratch` has size() entries and belongs to the caller
  // (one per thread solving at once).
  void solve(std::span<double> values, std::span<double> scratch) const noexcept;
  // GAME-061: two right-hand sides at once, each giving the bits solve() gives it; `scratch`
  // has 2 * size() entries.
  void solve_pair(std::span<double> first, std::span<double> second, std::span<double> scratch) const noexcept;
  [[nodiscard]] std::size_t size() const noexcept { return diagonal_.size(); }
  [[nodiscard]] std::size_t nonzeros() const noexcept { return rows_.size(); }
  [[nodiscard]] std::size_t bytes() const noexcept;

private:
  std::vector<std::uint32_t> order_;    // factor position -> unknown
  std::vector<std::uint32_t> columns_;  // start of each factor column in rows_/values_
  std::vector<std::uint32_t> rows_;
  std::vector<double> values_;
  std::vector<double> diagonal_;
};

}  // namespace vecto::geometry
