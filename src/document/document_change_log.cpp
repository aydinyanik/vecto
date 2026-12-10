#include "vecto/core/document_change_log.hpp"

#include <algorithm>
#include <string_view>
#include <unordered_set>

namespace vecto::core {

void DocumentChangeLog::drop_after(std::uint64_t revision) {
  std::erase_if(entries_, [&](const Entry& entry) { return entry.range.to > revision; });
  if (newest_ && newest_->to > revision) newest_.reset();
}

void DocumentChangeLog::advance(std::uint64_t from, std::uint64_t to, std::vector<Uuid>&& previous_nodes,
                                bool previous_affects_geometry) {
  drop_after(from);
  if (newest_) {
    entries_.push_back({*newest_, std::make_shared<const std::vector<Uuid>>(std::move(previous_nodes)),
                        previous_affects_geometry});
  }
  newest_ = Range{from, to};
  node_count_ = 0;
  for (const auto& entry : entries_) node_count_ += entry.nodes->size();
  std::size_t drop = 0;
  while (drop < entries_.size() &&
         (entries_.size() - drop > kMaxEntries || node_count_ > kMaxNodes))
    node_count_ -= entries_[drop++].nodes->size();
  entries_.erase(entries_.begin(), entries_.begin() + static_cast<std::ptrdiff_t>(drop));
}

void DocumentChangeLog::retarget(std::uint64_t from, std::uint64_t to) {
  drop_after(from);
  newest_ = Range{from, to};
}

std::optional<RevisionChanges> DocumentChangeLog::since(std::uint64_t since, std::uint64_t current,
    const std::vector<Uuid>& newest_nodes, bool newest_affects_geometry) const {
  RevisionChanges result;
  if (since == current) return result;
  if (since > current || !newest_ || newest_->to != current) return std::nullopt;
  std::unordered_set<std::string_view> seen;
  // Newest first, so the final mutation's nodes lead as in last_changed_nodes().
  const auto add = [&](const std::vector<Uuid>& nodes) {
    for (const auto& id : nodes)
      if (seen.insert(id.text()).second) result.nodes.push_back(id);
  };
  add(newest_nodes);
  result.affects_geometry = newest_affects_geometry;
  result.unattributed = newest_nodes.empty();
  if (newest_->from <= since) return result;
  auto expected = newest_->from;
  for (auto entry = entries_.rbegin(); entry != entries_.rend(); ++entry) {
    if (entry->range.to != expected) return std::nullopt;
    result.affects_geometry |= entry->affects_geometry;
    result.unattributed |= entry->nodes->empty();
    add(*entry->nodes);
    if (entry->range.from <= since) return result;
    expected = entry->range.from;
  }
  return std::nullopt;
}

}  // namespace vecto::core
