#pragma once

#include <atomic>
#include <cstddef>
#include <initializer_list>
#include <memory>
#include <utility>
#include <vector>

namespace vecto::core::detail {

// Ensures `data` is owned by this holder alone and returns it. A sole owner is
// reused; a shared value is copied first, so other holders keep their snapshot.
// No other holder can gain a reference meanwhile without reading this holder,
// which would race with the write anyway. The fence pairs with the release in
// another holder's final decrement, so its earlier reads finish before ours write.
template <class T> T& detach_shared(std::shared_ptr<T>& data) {
  if (!data) data = std::make_shared<T>();
  else if (data.use_count() != 1) data = std::make_shared<T>(std::as_const(*data));
  else std::atomic_thread_fence(std::memory_order_acquire);
  return *data;
}

// A value shared by document copies until one of them writes it. Const access
// reads the shared value; non-const access detaches first. Pointers and
// references from earlier access may then refer to another copy's value: do not
// hold them across non-const access to the same holder.
template <class T> class CowValue {
public:
  CowValue() = default;
  CowValue(T value) : data_(std::make_shared<T>(std::move(value))) {}
  [[nodiscard]] const T& get() const noexcept { return data_ ? *data_ : fallback(); }
  // Never written or assigned: get() is the default T{}.
  [[nodiscard]] bool unset() const noexcept { return !data_; }
  [[nodiscard]] const T& operator*() const noexcept { return get(); }
  [[nodiscard]] const T* operator->() const noexcept { return &get(); }
  [[nodiscard]] T& write() { return detach_shared(data_); }
  [[nodiscard]] T& operator*() { return write(); }
  [[nodiscard]] T* operator->() { return &write(); }
  CowValue& operator=(T value) { data_ = std::make_shared<T>(std::move(value)); return *this; }
  friend bool operator==(const CowValue& left, const CowValue& right) {
    return left.data_ == right.data_ || left.get() == right.get();
  }

private:
  static const T& fallback() noexcept { static const T value{}; return value; }
  std::shared_ptr<T> data_;
};

template <class T> class CowSpare;

// A vector shared by document copies until one of them writes it, with the
// sharing rules of CowValue. Non-const element access and iteration detach, so
// iterate through values() (or a const reference) when only reading.
template <class T> class CowVector {
public:
  using value_type = T;
  using iterator = typename std::vector<T>::iterator;
  using const_iterator = typename std::vector<T>::const_iterator;

  CowVector() = default;
  CowVector(std::vector<T> values) { assign(std::move(values)); }
  CowVector(std::initializer_list<T> values) : CowVector(std::vector<T>(values)) {}
  CowVector& operator=(std::vector<T> values) { assign(std::move(values)); return *this; }

  [[nodiscard]] const std::vector<T>& values() const noexcept { return data_ ? *data_ : empty_values(); }
  operator const std::vector<T>&() const noexcept { return values(); }
  [[nodiscard]] std::vector<T>& write() { return detach_shared(data_); }

  [[nodiscard]] std::size_t size() const noexcept { return values().size(); }
  [[nodiscard]] bool empty() const noexcept { return values().empty(); }
  [[nodiscard]] const_iterator begin() const noexcept { return values().begin(); }
  [[nodiscard]] const_iterator end() const noexcept { return values().end(); }
  [[nodiscard]] const_iterator cbegin() const noexcept { return values().begin(); }
  [[nodiscard]] const_iterator cend() const noexcept { return values().end(); }
  [[nodiscard]] const T& operator[](std::size_t position) const noexcept { return values()[position]; }
  [[nodiscard]] const T& front() const noexcept { return values().front(); }
  [[nodiscard]] const T& back() const noexcept { return values().back(); }

  // An empty vector has nothing to write, so iterating it neither copies nor
  // allocates; use write() for iterators passed to insert or erase.
  [[nodiscard]] iterator begin() { return empty() ? iterator{} : write().begin(); }
  [[nodiscard]] iterator end() { return empty() ? iterator{} : write().end(); }
  [[nodiscard]] T& operator[](std::size_t position) { return write()[position]; }
  [[nodiscard]] T& front() { return write().front(); }
  [[nodiscard]] T& back() { return write().back(); }
  void push_back(T value) { write().push_back(std::move(value)); }
  template <class... Args> T& emplace_back(Args&&... args) {
    return write().emplace_back(std::forward<Args>(args)...);
  }
  void pop_back() { write().pop_back(); }
  void reserve(std::size_t count) { write().reserve(count); }
  void clear() noexcept { data_.reset(); }
  // Removes matching elements; the predicate sees each element read-only.
  // Detaches only when something is removed.
  template <class Predicate> std::size_t erase_if(Predicate&& erase) {
    const auto& current = values();
    std::size_t first = 0;
    while (first < current.size() && !static_cast<bool>(erase(current[first]))) ++first;
    if (first == current.size()) return 0;
    auto& owned = write();
    std::size_t write_at = first;
    for (std::size_t read = first + 1; read < owned.size(); ++read)
      if (!static_cast<bool>(erase(std::as_const(owned[read])))) owned[write_at++] = std::move(owned[read]);
    const auto count = owned.size() - write_at;
    owned.erase(owned.begin() + static_cast<std::ptrdiff_t>(write_at), owned.end());
    return count;
  }

  friend bool operator==(const CowVector& left, const CowVector& right) {
    return left.data_ == right.data_ || left.values() == right.values();
  }

private:
  friend class CowSpare<T>;
  void assign(std::vector<T>&& values) {
    if (values.empty()) data_.reset();
    else data_ = std::make_shared<std::vector<T>>(std::move(values));
  }
  static const std::vector<T>& empty_values() noexcept { static const std::vector<T> values; return values; }
  std::shared_ptr<std::vector<T>> data_;
};

// Lets one holder of a CowVector write single elements of a shared vector without copying
// every element each time.
//
// Writing one element of a vector that a snapshot shares copies the whole vector. The
// vector this holder had before that copy holds the same elements except those written
// since. write() keeps it as the base, and once every snapshot has released it, copies only
// those elements into it and makes it the holder's vector; the shared one becomes the base.
//
// The result is the vector a full copy would give. The base is held here, so no other
// holder can be its sole owner and write it in place. The holder's vector is written in
// place only by this holder, and the owner of this object must route every such write
// through write() or call reset() first. A copy of the owner starts without a base; it
// shares the vector, not the history of its writes.
template <class T> class CowSpare {
public:
  CowSpare() = default;
  CowSpare(const CowSpare&) noexcept {}
  CowSpare(CowSpare&&) noexcept = default;
  CowSpare& operator=(const CowSpare&) noexcept {
    reset();
    return *this;
  }
  CowSpare& operator=(CowSpare&&) noexcept = default;
  // Not part of the value: two stores with equal elements are equal.
  friend bool operator==(const CowSpare&, const CowSpare&) noexcept { return true; }

  // The element at `position` of `values`, writable. Other holders keep their snapshot.
  [[nodiscard]] T& write(CowVector<T>& values, std::size_t position) {
    auto& data = values.data_;
    if (!data) return values.write()[position];
    if (data.use_count() == 1) {
      // Sole owner: written in place, like detach_shared.
      std::atomic_thread_fence(std::memory_order_acquire);
      if (base_) note(position, data->size());
      return (*data)[position];
    }
    if (base_ && base_.use_count() == 1 && base_->size() == data->size()) {
      // The last snapshot of the base was released, possibly on another thread.
      std::atomic_thread_fence(std::memory_order_acquire);
      for (const auto written : differing_) (*base_)[written] = std::as_const(*data)[written];
      data.swap(base_);
    } else {
      base_ = std::exchange(data, std::make_shared<std::vector<T>>(std::as_const(*data)));
    }
    differing_.clear();
    differing_.push_back(position);
    return (*data)[position];
  }

  // Forgets the base. Call before any write that does not go through write().
  void reset() noexcept {
    base_.reset();
    differing_.clear();
  }

private:
  void note(std::size_t position, std::size_t size) {
    // A vector that stays unshared needs no base; do not let the list grow without bound.
    if (differing_.size() > size) reset();
    else differing_.push_back(position);
  }

  // Equal to the holder's vector except at differing_.
  std::shared_ptr<std::vector<T>> base_;
  std::vector<std::size_t> differing_;
};

}  // namespace vecto::core::detail
