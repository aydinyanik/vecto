#pragma once
#include <initializer_list>
#include <memory>
#include <span>
#include <utility>
#include <vector>

namespace vecto::core {
// Evaluated populations and paint are shared across immutable frame snapshots.
// Writable access detaches before any mutation.
template<class Entry> class EvaluatedSharedVector final {
 public:
  using Storage = std::vector<Entry>;
  using value_type = typename Storage::value_type;
  using iterator = typename Storage::iterator;
  using const_iterator = typename Storage::const_iterator;

  EvaluatedSharedVector() = default;
  explicit EvaluatedSharedVector(std::shared_ptr<Storage> values)
      : values_(std::move(values)) {}
  EvaluatedSharedVector(Storage values)
      : values_(std::make_shared<Storage>(std::move(values))) {}
  EvaluatedSharedVector(std::initializer_list<value_type> values)
      : EvaluatedSharedVector(Storage(values)) {}
  EvaluatedSharedVector& operator=(Storage values) {
    values_ = std::make_shared<Storage>(std::move(values));
    return *this;
  }
  EvaluatedSharedVector& operator=(std::initializer_list<value_type> values) {
    return *this = Storage(values);
  }

  [[nodiscard]] const Storage& view() const noexcept {
    static const Storage empty;
    return values_ ? *values_ : empty;
  }
  [[nodiscard]] Storage& edit() {
    if (!values_) values_ = std::make_shared<Storage>();
    else if (values_.use_count() != 1) values_ = std::make_shared<Storage>(*values_);
    return *values_;
  }
  operator const Storage&() const noexcept { return view(); }
  operator std::span<const Entry>() const noexcept { return view(); }
  // The shared storage itself, for code that manages which snapshots hold it. Writing
  // through it bypasses the copy edit() makes for other holders.
  [[nodiscard]] const std::shared_ptr<Storage>& storage() const noexcept { return values_; }
  // True when another snapshot also holds this storage; edit() would copy.
  [[nodiscard]] bool shared() const noexcept { return values_ && values_.use_count() > 1; }
  [[nodiscard]] bool empty() const noexcept { return view().empty(); }
  [[nodiscard]] std::size_t size() const noexcept { return view().size(); }
  [[nodiscard]] std::size_t capacity() const noexcept { return view().capacity(); }
  const value_type* data() const noexcept { return view().data(); }
  const_iterator begin() const noexcept { return view().begin(); }
  const_iterator end() const noexcept { return view().end(); }
  auto rbegin() const noexcept { return view().rbegin(); }
  auto rend() const noexcept { return view().rend(); }
  iterator begin() { return edit().begin(); }
  iterator end() { return edit().end(); }
  const value_type& front() const { return view().front(); }
  const value_type& back() const { return view().back(); }
  const value_type& operator[](std::size_t index) const { return view()[index]; }
  value_type& front() { return edit().front(); }
  value_type& back() { return edit().back(); }
  value_type& operator[](std::size_t index) { return edit()[index]; }
  void clear() noexcept { values_.reset(); }
  void resize(std::size_t count) { edit().resize(count); }
  void reserve(std::size_t count) { edit().reserve(count); }
  void push_back(value_type value) { edit().push_back(std::move(value)); }
  template <typename... Args> value_type& emplace_back(Args&&... args) {
    return edit().emplace_back(std::forward<Args>(args)...);
  }
  template <typename Iterator>
  iterator insert(const_iterator position, Iterator first, Iterator last) {
    const auto offset = position - view().begin();
    auto& values = edit();
    return values.insert(values.begin() + offset, first, last);
  }
  friend bool operator==(const EvaluatedSharedVector& left,
                         const EvaluatedSharedVector& right) {
    return left.values_ == right.values_ || left.view() == right.view();
  }

 private:
  std::shared_ptr<Storage> values_;
};
} // namespace vecto::core
