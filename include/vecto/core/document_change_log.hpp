#pragma once

#include "vecto/core/document_value_types.hpp"
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

namespace vecto::core {

// Everything that changed across one or more document revisions.
struct RevisionChanges {
  std::vector<Uuid> nodes;
  bool affects_geometry{};
  // A covered mutation named no nodes (artboards, swatches, shared roles).
  bool unattributed{};
};

// A bounded record of recent mutations, so an evaluator that missed revisions
// can update only what changed instead of discarding its caches.
//
// The newest change's nodes stay in the document's last-change list; the log
// only knows its revision range. When a mutation replaces that list, the old
// list is moved into the log, so recording never copies node lists. Archived
// entries are shared, so copying a document does not copy them either.
class DocumentChangeLog final {
 public:
  static constexpr std::size_t kMaxEntries = 64;
  static constexpr std::size_t kMaxNodes = 65536;

  // Starts the newest change, from revision `from` to `to`. The change it
  // replaces is archived with the nodes the document is discarding. Archived
  // changes newer than `from` belong to replaced history and are dropped.
  void advance(std::uint64_t from, std::uint64_t to, std::vector<Uuid>&& previous_nodes,
               bool previous_affects_geometry);
  // Sets the newest change's range when its nodes were rewritten in place.
  void retarget(std::uint64_t from, std::uint64_t to);
  void clear() noexcept { entries_.clear(); newest_.reset(); node_count_ = 0; }
  // Changes after `since` up to `current`, or nullopt when the log no longer
  // covers that range; the caller must then treat every node as changed.
  [[nodiscard]] std::optional<RevisionChanges> since(std::uint64_t since, std::uint64_t current,
      const std::vector<Uuid>& newest_nodes, bool newest_affects_geometry) const;

 private:
  struct Range { std::uint64_t from{}, to{}; };
  struct Entry {
    Range range;
    std::shared_ptr<const std::vector<Uuid>> nodes;
    bool affects_geometry{};
  };
  void drop_after(std::uint64_t revision);
  std::vector<Entry> entries_;  // archived, oldest first
  std::optional<Range> newest_;
  std::size_t node_count_{};
};

}  // namespace vecto::core
