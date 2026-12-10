#include "vecto/geometry/sparse_ldlt.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

// GAME-061: SSE2 is part of every x86-64 CPU, so no runtime detection is needed. Only plain
// multiplies, subtractions and loads are used (no fused multiply-add).
#if defined(__SSE2__) || defined(_M_X64) || (defined(_M_IX86_FP) && _M_IX86_FP >= 2)
#include <emmintrin.h>
#define VECTO_SPARSE_SSE2 1
#else
#define VECTO_SPARSE_SSE2 0
#endif

namespace vecto::geometry {
namespace {
constexpr std::uint32_t kNone = std::numeric_limits<std::uint32_t>::max();
// Subsets this small are ordered as they come; dissecting them gains nothing.
constexpr std::size_t kLeafSize = 24;

struct Graph final {
  std::vector<std::uint32_t> start;  // CSR over unknowns, both triangles, no diagonal
  std::vector<std::uint32_t> next;
};

// Nested dissection: split each subset at its median along its longer side, order
// both halves first and the separator (left vertices touching the right half) last.
void dissect(const Graph& graph, std::span<const core::Point> positions, std::vector<std::uint32_t>& subset,
             std::vector<std::uint32_t>& stamp, std::vector<std::uint8_t>& side, std::uint32_t& next_stamp,
             std::vector<std::uint32_t>& order) {
  if (subset.size() <= kLeafSize) {
    order.insert(order.end(), subset.begin(), subset.end());
    return;
  }
  double min_x = std::numeric_limits<double>::infinity(), min_y = min_x, max_x = -min_x, max_y = -min_x;
  for (const auto v : subset) {
    min_x = std::min(min_x, positions[v].x), max_x = std::max(max_x, positions[v].x);
    min_y = std::min(min_y, positions[v].y), max_y = std::max(max_y, positions[v].y);
  }
  const bool horizontal = max_x - min_x >= max_y - min_y;
  const auto key = [&](std::uint32_t v) { return horizontal ? positions[v].x : positions[v].y; };
  const auto middle = subset.begin() + std::ptrdiff_t(subset.size() / 2);
  std::nth_element(subset.begin(), middle, subset.end(),
                   [&](std::uint32_t a, std::uint32_t b) { return key(a) < key(b) || (key(a) == key(b) && a < b); });
  const auto id = ++next_stamp;
  for (auto it = subset.begin(); it != subset.end(); ++it) {
    stamp[*it] = id;
    side[*it] = it < middle ? 0 : 1;
  }
  // nth_element fixes which vertices fall on each side but leaves their order to the
  // standard library, which differs between platforms; the order of the halves becomes
  // the elimination order, so it is set here by vertex index (decision D8).
  std::sort(subset.begin(), subset.end());
  std::vector<std::uint32_t> left, right, separator;
  left.reserve(subset.size() / 2 + 1);
  right.reserve(subset.size() / 2 + 1);
  for (auto it = subset.begin(); it != subset.end(); ++it) {
    const auto v = *it;
    if (side[v]) { right.push_back(v); continue; }
    bool touches = false;
    for (auto e = graph.start[v]; e < graph.start[v + 1] && !touches; ++e)
      touches = stamp[graph.next[e]] == id && side[graph.next[e]] == 1;
    (touches ? separator : left).push_back(v);
  }
  // A degenerate split (all on one line) orders the subset as it is.
  if (left.empty() || right.empty()) {
    order.insert(order.end(), subset.begin(), subset.end());
    return;
  }
  subset.clear();
  subset.shrink_to_fit();
  dissect(graph, positions, left, stamp, side, next_stamp, order);
  dissect(graph, positions, right, stamp, side, next_stamp, order);
  order.insert(order.end(), separator.begin(), separator.end());
}
}  // namespace

bool SparseLdlt::factor(std::size_t size, std::span<const SparseEntry> entries, std::span<const core::Point> positions) {
  order_.clear(), columns_.clear(), rows_.clear(), values_.clear(), diagonal_.clear();
  if (size == 0 || positions.size() != size || size >= kNone) return false;
  const auto n = std::uint32_t(size);
  // The matrix by unknown, both triangles, duplicates summed.
  std::vector<std::uint32_t> counts(n + 1, 0);
  for (const auto& e : entries) {
    if (e.row >= n || e.column >= n) return false;
    ++counts[e.row];
    if (e.row != e.column) ++counts[e.column];
  }
  std::vector<std::uint32_t> start(n + 1, 0);
  for (std::uint32_t i = 0; i < n; ++i) start[i + 1] = start[i] + counts[i];
  std::vector<std::uint32_t> column(start.back());
  std::vector<double> value(start.back());
  std::vector<std::uint32_t> fill(start.begin(), start.end() - 1);
  for (const auto& e : entries) {
    column[fill[e.row]] = e.column, value[fill[e.row]++] = e.value;
    if (e.row != e.column) column[fill[e.column]] = e.row, value[fill[e.column]++] = e.value;
  }
  // Ordering graph without the diagonal.
  Graph graph;
  graph.start.assign(n + 1, 0);
  for (std::uint32_t i = 0; i < n; ++i)
    for (auto p = start[i]; p < start[i + 1]; ++p)
      if (column[p] != i) ++graph.start[i + 1];
  for (std::uint32_t i = 0; i < n; ++i) graph.start[i + 1] += graph.start[i];
  graph.next.resize(graph.start.back());
  {
    std::vector<std::uint32_t> at(graph.start.begin(), graph.start.end() - 1);
    for (std::uint32_t i = 0; i < n; ++i)
      for (auto p = start[i]; p < start[i + 1]; ++p)
        if (column[p] != i) graph.next[at[i]++] = column[p];
  }
  {
    std::vector<std::uint32_t> subset(n);
    for (std::uint32_t i = 0; i < n; ++i) subset[i] = i;
    std::vector<std::uint32_t> stamp(n, 0);
    std::vector<std::uint8_t> side(n, 0);
    std::uint32_t next_stamp = 0;
    order_.reserve(n);
    dissect(graph, positions, subset, stamp, side, next_stamp, order_);
  }
  if (order_.size() != n) return false;
  std::vector<std::uint32_t> position_of(n);
  for (std::uint32_t k = 0; k < n; ++k) position_of[order_[k]] = k;

  // Upper triangle of the permuted matrix by column: entries (i, k) with i <= k.
  std::vector<std::uint32_t> upper_start(n + 1, 0);
  for (std::uint32_t old = 0; old < n; ++old)
    for (auto p = start[old]; p < start[old + 1]; ++p)
      if (position_of[column[p]] <= position_of[old]) ++upper_start[position_of[old] + 1];
  for (std::uint32_t k = 0; k < n; ++k) upper_start[k + 1] += upper_start[k];
  std::vector<std::uint32_t> upper_row(upper_start.back());
  std::vector<double> upper_value(upper_start.back());
  {
    std::vector<std::uint32_t> at(upper_start.begin(), upper_start.end() - 1);
    for (std::uint32_t old = 0; old < n; ++old) {
      const auto k = position_of[old];
      for (auto p = start[old]; p < start[old + 1]; ++p)
        if (const auto i = position_of[column[p]]; i <= k) upper_row[at[k]] = i, upper_value[at[k]++] = value[p];
    }
  }

  // Symbolic: elimination tree and column counts (Davis, LDL).
  std::vector<std::uint32_t> parent(n, kNone), flag(n), lnz(n, 0);
  for (std::uint32_t k = 0; k < n; ++k) {
    flag[k] = k;
    for (auto p = upper_start[k]; p < upper_start[k + 1]; ++p)
      for (auto i = upper_row[p]; i < k && flag[i] != k; i = parent[i]) {
        if (parent[i] == kNone) parent[i] = k;
        ++lnz[i];
        flag[i] = k;
      }
  }
  columns_.assign(n + 1, 0);
  for (std::uint32_t k = 0; k < n; ++k) {
    if (std::uint64_t(columns_[k]) + lnz[k] >= kNone) return false;
    columns_[k + 1] = columns_[k] + lnz[k];
  }
  rows_.resize(columns_.back());
  values_.resize(columns_.back());
  diagonal_.assign(n, 0);

  // Numeric: row k of L from a sparse triangular solve along the tree.
  std::vector<double> y(n, 0);
  std::vector<std::uint32_t> pattern(n), lengths(n, 0);
  for (std::uint32_t k = 0; k < n; ++k) {
    auto top = n;
    flag[k] = k;
    for (auto p = upper_start[k]; p < upper_start[k + 1]; ++p) {
      auto i = upper_row[p];
      y[i] += upper_value[p];
      std::uint32_t length = 0;
      for (; flag[i] != k; i = parent[i]) {
        pattern[length++] = i;
        flag[i] = k;
      }
      while (length > 0) pattern[--top] = pattern[--length];
    }
    double d = y[k];
    y[k] = 0;
    for (; top < n; ++top) {
      const auto i = pattern[top];
      const double yi = y[i];
      y[i] = 0;
      const auto end = columns_[i] + lengths[i];
      for (auto p = columns_[i]; p < end; ++p) y[rows_[p]] -= values_[p] * yi;
      const double l = yi / diagonal_[i];
      d -= l * yi;
      rows_[end] = k;
      values_[end] = l;
      ++lengths[i];
    }
    if (!(d > 0) || !std::isfinite(d)) {
      order_.clear(), columns_.clear(), rows_.clear(), values_.clear(), diagonal_.clear();
      return false;
    }
    diagonal_[k] = d;
  }
  return true;
}

void SparseLdlt::solve(std::span<double> values) const {
  if (values.size() != diagonal_.size()) return;
  std::vector<double> scratch(diagonal_.size());
  solve(values, scratch);
}

void SparseLdlt::solve(std::span<double> values, std::span<double> x) const noexcept {
  const auto n = diagonal_.size();
  if (values.size() != n || x.size() < n) return;
  for (std::size_t k = 0; k < n; ++k) x[k] = values[order_[k]];
  for (std::size_t j = 0; j < n; ++j) {
    const double xj = x[j];
    if (xj != 0)
      for (auto p = columns_[j]; p < columns_[j + 1]; ++p) x[rows_[p]] -= values_[p] * xj;
  }
  for (std::size_t j = 0; j < n; ++j) x[j] /= diagonal_[j];
  for (std::size_t j = n; j-- > 0;) {
    double xj = x[j];
    for (auto p = columns_[j]; p < columns_[j + 1]; ++p) xj -= values_[p] * x[rows_[p]];
    x[j] = xj;
  }
  for (std::size_t k = 0; k < n; ++k) values[order_[k]] = x[k];
}

// GAME-061: two right-hand sides in one sweep. Each value goes through exactly the
// operations solve() applies to it, in the same order (a product, then a difference or a
// quotient; no fused multiply-add), so both results are the bits two solve() calls give.
// The two values of an unknown sit side by side, so one read of the factor serves both, and
// on x86-64 one SSE2 instruction does the same operation on both lanes (elsewhere the
// scalar loop below does it lane by lane).
void SparseLdlt::solve_pair(std::span<double> first, std::span<double> second, std::span<double> x) const noexcept {
  const auto n = diagonal_.size();
  if (first.size() != n || second.size() != n || x.size() < 2 * n) return;
  for (std::size_t k = 0; k < n; ++k) {
    x[2 * k] = first[order_[k]];
    x[2 * k + 1] = second[order_[k]];
  }
  double* const data = x.data();
  for (std::size_t j = 0; j < n; ++j) {
    const double x0 = data[2 * j], x1 = data[2 * j + 1];
    const auto begin = columns_[j], end = columns_[j + 1];
    // solve() skips a zero value; a lane whose value is zero must not change either (it
    // would turn a -0 below it into +0), so a mixed pair goes lane by lane.
    if (x0 != 0 && x1 != 0) {
#if VECTO_SPARSE_SSE2
      const __m128d xj = _mm_set_pd(x1, x0);
      for (auto p = begin; p < end; ++p) {
        double* const at = data + 2 * std::size_t(rows_[p]);
        _mm_storeu_pd(at, _mm_sub_pd(_mm_loadu_pd(at), _mm_mul_pd(_mm_set1_pd(values_[p]), xj)));
      }
#else
      for (auto p = begin; p < end; ++p) {
        double* const at = data + 2 * std::size_t(rows_[p]);
        at[0] -= values_[p] * x0;
        at[1] -= values_[p] * x1;
      }
#endif
    } else if (x0 != 0) {
      for (auto p = begin; p < end; ++p) data[2 * std::size_t(rows_[p])] -= values_[p] * x0;
    } else if (x1 != 0) {
      for (auto p = begin; p < end; ++p) data[2 * std::size_t(rows_[p]) + 1] -= values_[p] * x1;
    }
  }
  for (std::size_t j = 0; j < n; ++j) {
    data[2 * j] /= diagonal_[j];
    data[2 * j + 1] /= diagonal_[j];
  }
  for (std::size_t j = n; j-- > 0;) {
    const auto begin = columns_[j], end = columns_[j + 1];
#if VECTO_SPARSE_SSE2
    __m128d xj = _mm_loadu_pd(data + 2 * j);
    for (auto p = begin; p < end; ++p)
      xj = _mm_sub_pd(xj, _mm_mul_pd(_mm_set1_pd(values_[p]), _mm_loadu_pd(data + 2 * std::size_t(rows_[p]))));
    _mm_storeu_pd(data + 2 * j, xj);
#else
    double x0 = data[2 * j], x1 = data[2 * j + 1];
    for (auto p = begin; p < end; ++p) {
      const double* const at = data + 2 * std::size_t(rows_[p]);
      x0 -= values_[p] * at[0];
      x1 -= values_[p] * at[1];
    }
    data[2 * j] = x0;
    data[2 * j + 1] = x1;
#endif
  }
  for (std::size_t k = 0; k < n; ++k) {
    first[order_[k]] = data[2 * k];
    second[order_[k]] = data[2 * k + 1];
  }
}

std::size_t SparseLdlt::bytes() const noexcept {
  return order_.size() * 4 + columns_.size() * 4 + rows_.size() * 4 + values_.size() * 8 + diagonal_.size() * 8;
}

}  // namespace vecto::geometry
