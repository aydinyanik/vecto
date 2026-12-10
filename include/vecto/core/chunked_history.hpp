#pragma once
#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <compare>
#include <functional>
#include <iterator>
#include <memory>
#include <utility>
#include <vector>

namespace vecto::core {
// An append-mostly sequence stored in fixed-size chunks that copies share.
// Copying shares every chunk; a write detaches only the chunk it touches.
// Histories built from one prefix share it instead of copying it, and
// equality skips chunks both sides share.
template <class T> class ChunkedHistory final {
 public:
  static constexpr std::size_t kChunk = 128;
  struct Chunk final {
    std::vector<T> values;
    // One consumer-defined 128-bit summary of a full chunk, computed once.
    // Any write through the owning history clears it.
    [[nodiscard]] bool summary(std::uint64_t& low, std::uint64_t& high) const noexcept {
      if (!summarized_.load(std::memory_order_acquire)) return false;
      low = low_.load(std::memory_order_relaxed); high = high_.load(std::memory_order_relaxed); return true;
    }
    void set_summary(std::uint64_t low, std::uint64_t high) const noexcept {
      low_.store(low, std::memory_order_relaxed); high_.store(high, std::memory_order_relaxed);
      summarized_.store(true, std::memory_order_release);
    }
    void clear_summary() noexcept { summarized_.store(false, std::memory_order_relaxed); }
   private:
    mutable std::atomic<bool> summarized_{};
    mutable std::atomic<std::uint64_t> low_{}, high_{};
  };
  template <class Owner, class Value> class basic_iterator final {
   public:
    using iterator_category = std::random_access_iterator_tag;
    using value_type = T;
    using difference_type = std::ptrdiff_t;
    using pointer = Value*;
    using reference = Value&;
    basic_iterator() = default;
    basic_iterator(Owner* owner, std::size_t index) : owner_(owner), index_(index) {}
    reference operator*() const { return (*owner_)[index_]; }
    pointer operator->() const { return &(*owner_)[index_]; }
    reference operator[](difference_type n) const { return (*owner_)[index_ + n]; }
    basic_iterator& operator++() { ++index_; return *this; }
    basic_iterator operator++(int) { auto old = *this; ++index_; return old; }
    basic_iterator& operator--() { --index_; return *this; }
    basic_iterator operator--(int) { auto old = *this; --index_; return old; }
    basic_iterator& operator+=(difference_type n) { index_ += n; return *this; }
    basic_iterator& operator-=(difference_type n) { index_ -= n; return *this; }
    friend basic_iterator operator+(basic_iterator i, difference_type n) { return i += n; }
    friend basic_iterator operator+(difference_type n, basic_iterator i) { return i += n; }
    friend basic_iterator operator-(basic_iterator i, difference_type n) { return i -= n; }
    friend difference_type operator-(const basic_iterator& a, const basic_iterator& b) {
      return difference_type(a.index_) - difference_type(b.index_);
    }
    friend bool operator==(const basic_iterator& a, const basic_iterator& b) { return a.index_ == b.index_; }
    friend auto operator<=>(const basic_iterator& a, const basic_iterator& b) { return a.index_ <=> b.index_; }
   private:
    Owner* owner_{};
    std::size_t index_{};
  };
  using value_type = T;
  using size_type = std::size_t;
  using iterator = basic_iterator<ChunkedHistory, T>;
  using const_iterator = basic_iterator<const ChunkedHistory, const T>;

  ChunkedHistory() = default;
  ChunkedHistory(std::initializer_list<T> values) { for (const auto& value : values) push_back(value); }
  ChunkedHistory& operator=(std::initializer_list<T> values) {
    clear(); for (const auto& value : values) push_back(value); return *this;
  }
  [[nodiscard]] std::size_t size() const noexcept { return size_; }
  [[nodiscard]] bool empty() const noexcept { return size_ == 0; }
  // Storage this history references, for metadata admission (shared chunks count fully).
  [[nodiscard]] std::size_t capacity() const noexcept { return chunks_.size() * kChunk; }
  const T& operator[](std::size_t i) const { return chunks_[i / kChunk]->values[i % kChunk]; }
  T& operator[](std::size_t i) { return writable(i / kChunk).values[i % kChunk]; }
  const T& front() const { return (*this)[0]; }
  T& front() { return (*this)[0]; }
  const T& back() const { return (*this)[size_ - 1]; }
  T& back() { return (*this)[size_ - 1]; }
  const_iterator begin() const { return {this, 0}; }
  const_iterator end() const { return {this, size_}; }
  iterator begin() { return {this, 0}; }
  iterator end() { return {this, size_}; }
  template <class... Args> T& emplace_back(Args&&... args) {
    if (size_ == chunks_.size() * kChunk) {
      chunks_.push_back(std::make_shared<Chunk>()); chunks_.back()->values.reserve(kChunk);
    }
    auto& chunk = writable(size_ / kChunk);
    auto& value = chunk.values.emplace_back(std::forward<Args>(args)...);
    ++size_; return value;
  }
  void push_back(const T& value) { emplace_back(value); }
  void push_back(T&& value) { emplace_back(std::move(value)); }
  void clear() noexcept { chunks_.clear(); size_ = 0; }
  void resize(std::size_t n) { resize(n, T{}); }
  void resize(std::size_t n, const T& value) {
    if (n <= size_) { size_ = n; chunks_.resize((n + kChunk - 1) / kChunk); return; }
    while (size_ < n) push_back(value);
  }
  void assign(std::size_t n, const T& value) { clear(); resize(n, value); }
  // The first n elements, sharing every chunk they occupy.
  [[nodiscard]] ChunkedHistory prefix(std::size_t n) const {
    ChunkedHistory result; result.size_ = std::min(n, size_);
    result.chunks_.assign(chunks_.begin(), chunks_.begin() + std::ptrdiff_t((result.size_ + kChunk - 1) / kChunk));
    return result;
  }
  [[nodiscard]] std::size_t chunk_count() const noexcept { return chunks_.size(); }
  [[nodiscard]] const Chunk& chunk(std::size_t c) const noexcept { return *chunks_[c]; }
  [[nodiscard]] std::size_t chunk_used(std::size_t c) const noexcept { return std::min(kChunk, size_ - c * kChunk); }
  // Whether both histories reference the same storage for chunk c.
  [[nodiscard]] bool shares_chunk(const ChunkedHistory& other, std::size_t c) const noexcept {
    return c < chunks_.size() && c < other.chunks_.size() && chunks_[c] == other.chunks_[c];
  }
  // The first n elements of a and b are equal; shared chunks compare without reading.
  template <class Equal = std::equal_to<>>
  friend bool prefix_equal(const ChunkedHistory& a, const ChunkedHistory& b, std::size_t n, Equal equal = {}) {
    if (a.size_ < n || b.size_ < n) return false;
    for (std::size_t c = 0; c * kChunk < n; ++c) {
      const auto count = std::min(kChunk, n - c * kChunk);
      if (a.chunks_[c] == b.chunks_[c]) continue;
      const auto& left = a.chunks_[c]->values; const auto& right = b.chunks_[c]->values;
      for (std::size_t i = 0; i < count; ++i) if (!equal(left[i], right[i])) return false;
    }
    return true;
  }
  friend bool operator==(const ChunkedHistory& a, const ChunkedHistory& b) {
    return a.size_ == b.size_ && prefix_equal(a, b, a.size_);
  }
 private:
  // Detaches chunk c when another history shares it; drops elements beyond this size.
  Chunk& writable(std::size_t c) {
    auto& chunk = chunks_[c];
    const auto used = std::min(kChunk, size_ - std::min(size_, c * kChunk));
    if (chunk.use_count() != 1) {
      auto copy = std::make_shared<Chunk>(); copy->values.reserve(kChunk);
      copy->values.assign(chunk->values.begin(), chunk->values.begin() + std::ptrdiff_t(used));
      chunk = std::move(copy);
    } else if (chunk->values.size() > used) {
      chunk->values.erase(chunk->values.begin() + std::ptrdiff_t(used), chunk->values.end());
    }
    chunk->clear_summary();
    return *chunk;
  }
  std::vector<std::shared_ptr<Chunk>> chunks_;
  std::size_t size_{};
};
} // namespace vecto::core
