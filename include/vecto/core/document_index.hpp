#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <unordered_map>
#include <utility>
#include <vector>

#include "vecto/core/copy_on_write.hpp"
#include "vecto/core/document_value_types.hpp"

namespace vecto::core {
class Document;
struct VectoObjectIntent;
struct ObjectAppearanceIntent;
namespace detail {

// Indexed stores in object_of()/node_kind() lookup priority order. Appearances are
// keyed by owner in a separate map, because their owners are object ids.
enum class IndexedKind : std::uint8_t {
  physics_force, physics_constraint, text, group, instance, bend, boolean, blend,
  generate_modifier, effector, field, primitive, path, image, paint_layer, point_generator,
  point_cloud, mask, spline_3d, appearance
};

// Id -> storage position for a document's indexed stores. Document copies share
// one index and a structural edit detaches it first, so a published snapshot's
// index never changes. Valid documents hold unique ids. While invalid input is
// decoded or validated, a duplicate id keeps its highest-priority object (the
// last position within a kind; the first position for appearances) and sets
// duplicates(): other holders are then found by scanning, and a removal marks
// the index stale() until the document rebuilds it.
class DocumentIndex {
public:
  struct Entry { std::uint32_t position{}; IndexedKind kind{}; };
  [[nodiscard]] const Entry* object(Uuid id) const noexcept {
    const auto found = objects_.find(id);
    return found == objects_.end() ? nullptr : &found->second;
  }
  [[nodiscard]] const std::uint32_t* appearance(Uuid owner) const noexcept {
    const auto found = appearances_.find(owner);
    return found == appearances_.end() ? nullptr : &found->second;
  }
  [[nodiscard]] std::size_t object_count() const noexcept { return objects_.size(); }
  [[nodiscard]] bool duplicates() const noexcept { return duplicates_; }
  [[nodiscard]] bool stale() const noexcept { return stale_; }
  void add(IndexedKind kind, Uuid key, std::size_t position);
  void remove(IndexedKind kind, Uuid key) noexcept;
  void move(IndexedKind kind, Uuid key, std::size_t position) noexcept;

private:
  std::unordered_map<Uuid, Entry> objects_;
  std::unordered_map<Uuid, std::uint32_t> appearances_;
  bool duplicates_{};
  bool stale_{};
};

// Artboard and child position of each artboard root, rebuilt after structural
// changes. Readers verify a slot before trusting it, so a stale entry is only slow.
struct ArtboardRootIndex {
  struct Slot { std::uint32_t artboard{}, child{}; };
  std::unordered_map<Uuid, Slot> roots;
};

// Intent storage whose shape (insertions, removals, order) changes only through
// Document, which keeps its DocumentIndex current. Elements may be edited in
// place, except for their id (or appearance owner). Document copies share the
// elements until one of them writes (see CowVector); non-const access detaches.
template <class T, IndexedKind Kind> class IndexedStore {
public:
  using value_type = T;
  static constexpr IndexedKind kind = Kind;
  using iterator = typename std::vector<T>::iterator;
  using const_iterator = typename std::vector<T>::const_iterator;

  [[nodiscard]] const std::vector<T>& values() const noexcept { return values_.values(); }
  operator const std::vector<T>&() const noexcept { return values(); }
  [[nodiscard]] std::size_t size() const noexcept { return values_.size(); }
  [[nodiscard]] bool empty() const noexcept { return values_.empty(); }
  // Writable iteration can reach every element: it gives up the spare (see spare_).
  [[nodiscard]] iterator begin() {
    spare_.reset();
    return values_.begin();
  }
  [[nodiscard]] iterator end() {
    spare_.reset();
    return values_.end();
  }
  [[nodiscard]] const_iterator begin() const noexcept { return values_.begin(); }
  [[nodiscard]] const_iterator end() const noexcept { return values_.end(); }
  // The one write the spare follows: a single element, as mutable_find and the node
  // visitors make it.
  [[nodiscard]] T& operator[](std::size_t position) { return spare_.write(values_, position); }
  [[nodiscard]] const T& operator[](std::size_t position) const noexcept { return values_[position]; }
  [[nodiscard]] T& back() {
    spare_.reset();
    return values_.back();
  }
  [[nodiscard]] const T& back() const noexcept { return values_.back(); }
  friend bool operator==(const IndexedStore&, const IndexedStore&) = default;

private:
  friend class vecto::core::Document;
  static Uuid key(const T& value) noexcept {
    if constexpr (Kind == IndexedKind::appearance) return value.owner;
    else return value.id;
  }
  T& push_back(DocumentIndex& index, T value) {
    spare_.reset();
    auto& values = values_.write();
    values.push_back(std::move(value));
    index.add(Kind, key(values.back()), values.size() - 1);
    return values.back();
  }
  void pop_back(DocumentIndex& index) {
    index.remove(Kind, key(values_.values().back()));
    spare_.reset();
    values_.pop_back();
  }
  // The predicate sees the unmodified store; removal and reindexing follow.
  // Detaches only when something is removed.
  template <class Predicate> std::size_t erase_if(DocumentIndex& index, Predicate&& erase) {
    const auto& current = values_.values();
    std::vector<bool> erased(current.size());
    bool any = false;
    for (std::size_t position = 0; position < current.size(); ++position) {
      const bool hit = static_cast<bool>(erase(current[position]));
      erased[position] = hit;
      any = any || hit;
    }
    if (!any) return 0;
    spare_.reset();
    auto& values = values_.write();
    std::size_t write = 0;
    for (std::size_t read = 0; read < values.size(); ++read) {
      if (erased[read]) { index.remove(Kind, key(values[read])); continue; }
      if (write != read) {
        values[write] = std::move(values[read]);
        index.move(Kind, key(values[write]), write);
      }
      ++write;
    }
    const auto count = values.size() - write;
    values.erase(values.begin() + static_cast<std::ptrdiff_t>(write), values.end());
    return count;
  }
  CowVector<T> values_;
  // Editing one element of a store that an evaluation or history snapshot shares would copy
  // every element; the spare reuses the previous vector instead (see CowSpare). Every write
  // of values_ above either goes through it or resets it.
  CowSpare<T> spare_;
};

// Node records an evaluation copy reads in place of the stored ones: an Instance's
// source evaluated with its overrides (INSTANCE-002). Shared by copies, never
// serialized; mutable access still reaches the stored records.
struct NodeOverlay final {
  struct Record final {
    IndexedKind kind{};
    std::shared_ptr<const void> value;  // the node's intent
    const VectoObjectIntent* object{};  // the same intent as its object
  };
  std::unordered_map<Uuid, Record> records;
  // Base appearances by owner, which overrides of fills and strokes replace.
  std::unordered_map<Uuid, std::shared_ptr<const ObjectAppearanceIntent>> appearances;
  [[nodiscard]] const Record* find(const Uuid& id) const noexcept {
    const auto found = records.find(id);
    return found == records.end() ? nullptr : &found->second;
  }
};

}  // namespace detail
}  // namespace vecto::core
