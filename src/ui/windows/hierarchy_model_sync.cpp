#include "hierarchy_model.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/point_tag_commands.hpp"
#include "vecto/application/setup_package.hpp"

#include "vecto/core/generated_selection_outputs.hpp"

#include <algorithm>
#include <functional>
#include <unordered_map>

namespace vecto::ui::windows {

namespace {

using Kind = HierarchyRowKind;

bool is_owner_row(const HierarchyRow& row) { return hierarchy_owner_kind(row.key.kind); }

// A tag row's identity across parents: the same stack row of the same owner,
// so a stack that changes layout (flat FX to a Style row) keeps its rows.
struct TagIdentity {
  Kind kind{};
  std::uint32_t id{}, owner{}, style{};
  std::string key;
  bool operator==(const TagIdentity&) const = default;
};

struct TagIdentityHash {
  std::size_t operator()(const TagIdentity& value) const noexcept {
    std::size_t hash = std::hash<std::string>{}(value.key);
    for (const std::size_t part : {static_cast<std::size_t>(value.kind), std::size_t{value.id},
                                   std::size_t{value.owner}, std::size_t{value.style}})
      hash ^= part + 0x9e3779b97f4a7c15ULL + (hash << 6) + (hash >> 2);
    return hash;
  }
};

TagIdentity tag_identity(const HierarchyRowKey& key) {
  return {key.kind, key.id.handle(), key.owner.handle(), key.style.handle(), key.key};
}

void renumber(HierarchyRow& parent, std::size_t from) {
  for (auto index = from; index < parent.children.size(); ++index)
    parent.children[index]->row = static_cast<int>(index);
}

int row_depth(const HierarchyRow& row) {
  int depth = 0;
  for (const auto* parent = row.parent; parent; parent = parent->parent) ++depth;
  return depth;
}

}  // namespace

struct HierarchyModel::Reconcile {
  std::uint64_t sync{};
  // Tag rows that may move to another parent; object rows are found by id.
  std::unordered_map<TagIdentity, HierarchyRow*, TagIdentityHash> tags;
  std::unordered_set<const HierarchyRow*> reconciled;
  std::vector<std::pair<HierarchyRow*, std::size_t>> parents;
  std::vector<QPersistentModelIndex> created;
  std::vector<QPersistentModelIndex> placed;
  bool topology{};

  void pool(HierarchyRow& parent, bool deep) {
    for (auto& child : parent.children) {
      if (is_owner_row(*child)) {
        if (deep) pool(*child, deep);
        continue;
      }
      tags.emplace(tag_identity(child->key), child.get());
      pool(*child, deep);
    }
  }
};

HierarchyRow* HierarchyModel::owner_row(const core::Uuid& id) const {
  const auto found = rows_by_id_.find(id);
  return found == rows_by_id_.end() ? nullptr : found->second;
}

auto HierarchyModel::point_tag_state() const -> PointTagState {
  const auto& tag = editor_.point_tags.selected_point_selection_tag();
  if (!tag || !editor_.point_tags.active_point_selection_tag()) return std::nullopt;
  return std::tuple{tag->owner, tag->tag, editor_.point_tags.point_tag_editing()};
}

void HierarchyModel::forget(HierarchyRow& row) {
  if (is_owner_row(row)) {
    const auto found = rows_by_id_.find(row.key.id);
    if (found != rows_by_id_.end() && found->second == &row) rows_by_id_.erase(found);
  }
  shared_rows_.erase(&row);
  for (auto& child : row.children) forget(*child);
}

void HierarchyModel::rebuild() {
  beginResetModel();
  root_->children.clear();
  rows_by_id_.clear();
  shared_rows_.clear();
  deferred_.clear();
  deferred_all_ = false;
  const auto build = [this](auto&& self, HierarchyRow& parent) -> void {
    for (auto& key : child_keys(parent)) {
      auto row = std::make_unique<HierarchyRow>();
      row->key = std::move(key);
      row->parent = &parent;
      row->row = static_cast<int>(parent.children.size());
      if (is_owner_row(*row)) rows_by_id_[row->key.id] = row.get();
      parent.children.push_back(std::move(row));
      self(self, *parent.children.back());
    }
  };
  build(build, *root_);
  endResetModel();
}

void HierarchyModel::reconcile(HierarchyRow& parent, Reconcile& state, bool deep) {
  state.reconciled.insert(&parent);
  auto keys = child_keys(parent);
  const auto parent_index = index_of(parent);
  const auto rekey = [&](HierarchyRow& row, HierarchyRowKey& key) {
    if (row.key.owner == key.owner && row.key.style == key.style && row.key.definition == key.definition)
      return false;
    row.key = std::move(key);
    row.values.reset();
    return true;
  };
  for (std::size_t position = 0; position < keys.size(); ++position) {
    auto& key = keys[position];
    auto& children = parent.children;
    if (position < children.size() && children[position]->key.same_row(key)) {
      auto& row = *children[position];
      row.placed = state.sync;
      if (rekey(row, key)) {
        state.placed.emplace_back(index_of(row));
        emit dataChanged(index_of(row), index_of(row));
      }
      continue;
    }
    HierarchyRow* found = nullptr;
    for (auto index = position + 1; index < children.size() && !found; ++index)
      if (children[index]->key.same_row(key)) found = children[index].get();
    if (!found && hierarchy_owner_kind(key.kind))
      if (auto* row = owner_row(key.id); row && row->placed != state.sync) found = row;
    if (!found && !hierarchy_owner_kind(key.kind))
      if (const auto row = state.tags.find(tag_identity(key));
          row != state.tags.end() && row->second->placed != state.sync) found = row->second;
    const int destination = static_cast<int>(position);
    state.topology = true;
    if (found) {
      auto& from = *found->parent;
      const int source = found->row;
      beginMoveRows(index_of(from), source, source, parent_index, destination);
      auto owned = std::move(from.children[static_cast<std::size_t>(source)]);
      from.children.erase(from.children.begin() + source);
      renumber(from, static_cast<std::size_t>(source));
      owned->parent = &parent;
      owned->placed = state.sync;
      const bool rekeyed = rekey(*owned, key);
      children.insert(children.begin() + destination, std::move(owned));
      renumber(parent, position);
      endMoveRows();
      if (&from != &parent || rekeyed) state.placed.emplace_back(index_of(*found));
      continue;
    }
    beginInsertRows(parent_index, destination, destination);
    auto row = std::make_unique<HierarchyRow>();
    row->key = std::move(key);
    row->parent = &parent;
    row->created = state.sync;
    row->placed = state.sync;
    if (is_owner_row(*row)) rows_by_id_[row->key.id] = row.get();
    auto* created = row.get();
    children.insert(children.begin() + destination, std::move(row));
    renumber(parent, position);
    endInsertRows();
    state.created.emplace_back(index_of(*created));
  }
  state.parents.emplace_back(&parent, keys.size());
  // A shallow pass reconciles tag rows; object rows only when new (their
  // children may move in from elsewhere) or when they are owners themselves.
  for (std::size_t position = 0; position < keys.size(); ++position) {
    auto& child = *parent.children[position];
    const bool fresh = child.created == state.sync;
    if ((deep || fresh || !is_owner_row(child)) && !state.reconciled.contains(&child))
      reconcile(child, state, deep || fresh);
  }
}

void HierarchyModel::reconcile_owners(std::vector<HierarchyRow*> targets, Reconcile& state) {
  std::ranges::sort(targets);
  targets.erase(std::ranges::unique(targets).begin(), targets.end());
  std::ranges::stable_sort(targets, {}, [](const HierarchyRow* row) { return row_depth(*row); });
  const auto& document = editor_.session.document();
  for (auto* target : targets) {
    if (state.reconciled.contains(target)) continue;
    // A removed owner's parent drops its row; it has no rows to reconcile.
    if (target->key.kind == Kind::object && target->parent && !document.node_kind(target->key.id)) continue;
    if (target->key.kind == Kind::artboard && !document.find_artboard(target->key.id)) continue;
    state.pool(*target, false);
    reconcile(*target, state, false);
  }
}

void HierarchyModel::affected_owners(const core::EditorChangeSet& changes,
                                     std::unordered_set<const HierarchyRow*>& rows) const {
  std::unordered_set<core::Uuid> definitions;
  for (const auto& id : *changes.owners()) {
    if (const auto* row = owner_row(id)) rows.insert(row);
    for (const auto* document : {&changes.before(), &changes.after()})
      if (const auto* appearance = document->appearance.appearance_of(id))
        for (const auto& tag_id : appearance->style_tags)
          if (const auto* tag = document->appearance.find_style_tag(tag_id)) definitions.insert(tag->definition);
  }
  // Every owner of a linked Style shows how many owners share it.
  if (definitions.empty()) return;
  for (const auto& tag : changes.after().appearance.style_tags())
    if (definitions.contains(tag.definition))
      if (const auto* row = owner_row(tag.owner)) rows.insert(row);
}

void HierarchyModel::collect_owner(const HierarchyRow& owner, std::vector<const HierarchyRow*>& rows) const {
  rows.push_back(&owner);
  const auto tags = [&](auto&& self, const HierarchyRow& parent) -> void {
    for (const auto& child : parent.children) {
      if (is_owner_row(*child)) continue;
      rows.push_back(child.get());
      self(self, *child);
    }
  };
  tags(tags, owner);
}

void HierarchyModel::collect_point_tag(const PointTagState& tag, std::vector<const HierarchyRow*>& rows) const {
  if (!tag) return;
  const auto* owner = owner_row(std::get<0>(*tag));
  if (!owner) return;
  for (const auto& child : owner->children)
    if (child->key.kind == Kind::point_selection_tag && child->key.id == std::get<1>(*tag))
      rows.push_back(child.get());
}

void HierarchyModel::refresh_rows(std::vector<const HierarchyRow*> rows) {
  if (rows.empty()) return;
  for (const auto* row : rows) row->values.reset();
  std::ranges::sort(rows, [](const HierarchyRow* a, const HierarchyRow* b) {
    return a->parent != b->parent ? std::less<>{}(a->parent, b->parent) : a->row < b->row;
  });
  rows.erase(std::ranges::unique(rows).begin(), rows.end());
  // One signal per run of adjacent siblings.
  for (std::size_t first = 0; first < rows.size();) {
    auto last = first;
    while (last + 1 < rows.size() && rows[last + 1]->parent == rows[first]->parent &&
           rows[last + 1]->row == rows[last]->row + 1)
      ++last;
    emit dataChanged(index_of(*rows[first]), index_of(*rows[last]));
    first = last + 1;
  }
}

void HierarchyModel::refresh(const QModelIndex& row) {
  if (row.isValid()) refresh_rows({row_of(row)});
}

void HierarchyModel::invalidate_all() {
  ++generation_;
  shared_rows_.clear();
  // Every value is recomputed when read; the view repaints after the sync.
  if (!root_->children.empty())
    emit dataChanged(index(0, 0), index(static_cast<int>(root_->children.size()) - 1, 0));
}

bool HierarchyModel::inverted(const core::EditorChangeSet& changes) const {
  if (!changes.document || !changes.topology) return false;
  const auto& owners = changes.owners();
  if (!owners) return false;
  const auto& document = editor_.session.document();
  const auto below = [](const HierarchyRow* row, const HierarchyRow* ancestor) {
    for (auto* node = row ? row->parent : nullptr; node; node = node->parent)
      if (node == ancestor) return true;
    return false;
  };
  for (const auto& id : *owners)
    if (const auto* row = owner_row(id))
      for (auto parent = document.parent_of(id); parent; parent = document.parent_of(*parent))
        if (below(owner_row(*parent), row)) return true;
  return false;
}

void HierarchyModel::refresh_all() {
  deferred_all_ = true;
  invalidate_all();
}

auto HierarchyModel::sync(const core::EditorChangeSet& changes, bool preview) -> SyncResult {
  SyncResult result;
  bool scope_reset = false;
  if (package_scope_ && (package_session_ != editor_.session.document_session_generation() ||
      !application::setup_package(editor_.session.document(), *package_scope_))) {
    package_scope_.reset(); scope_reset = true;
  }
  if (scope_reset || changes.reset || root_->children.empty() || inverted(changes)) {
    rebuild();
    result.topology = true;
    const auto collect = [&](auto&& self, const HierarchyRow& parent) -> void {
      for (const auto& child : parent.children) {
        result.created.emplace_back(index_of(*child));
        self(self, *child);
      }
    };
    collect(collect, *root_);
    point_tag_ = point_tag_state();
    return result;
  }
  std::vector<const HierarchyRow*> refreshed;
  if (auto point_tag = point_tag_state(); point_tag != point_tag_) {
    collect_point_tag(point_tag_, refreshed);
    collect_point_tag(point_tag, refreshed);
    point_tag_ = std::move(point_tag);
  }
  // Artboard rows show the active board, and artboard edits name no nodes.
  if (changes.active_artboard || changes.document)
    for (const auto& board : root_->children) refreshed.push_back(board.get());
  std::vector<HierarchyRow*> targets;
  bool full = false;
  const auto refresh_shared = [&] {
    refreshed.insert(refreshed.end(), shared_rows_.begin(), shared_rows_.end());
    shared_rows_.clear();
  };
  if (changes.document) {
    if (changes.unattributed()) invalidate_all();
    else refresh_shared();
    if (package_scope_ && changes.topology) targets.push_back(root_.get());
    if (const auto& owners = changes.owners(); !owners) {
      full = true;
    } else {
      std::unordered_set<const HierarchyRow*> affected;
      affected_owners(changes, affected);
      const auto& document = editor_.session.document();
      for (const auto* row : affected) {
        collect_owner(*row, refreshed);
        // Cloner and Blend children label themselves by their parent.
        if (document.find_generate_modifier(row->key.id) || document.find_blend(row->key.id))
          for (const auto& child : row->children)
            if (child->key.kind == Kind::object) refreshed.push_back(child.get());
      }
      const auto add_parent = [&](const core::Uuid& id) {
        for (auto parent = document.parent_of(id); parent; parent = document.parent_of(*parent))
          if (auto* row = owner_row(*parent)) { targets.push_back(row); return; }
        if (const auto* board = document.owning_artboard(id))
          if (auto* row = owner_row(board->id)) targets.push_back(row);
      };
      for (const auto& id : *owners) {
        auto* row = owner_row(id);
        if (row) targets.push_back(row);
        if (!changes.topology) continue;
        if (row && row->parent != root_.get()) targets.push_back(row->parent);
        add_parent(id);
      }
      if (changes.topology && changes.unattributed()) targets.push_back(root_.get());
    }
  }
  if (changes.time) {
    if (!changes.document) refresh_shared();
    // Selection Set rows follow animated selection outputs in the sampled frame.
    for (const auto& track : editor_.session.document().composed_read_animation_tracks())
      if (track.property.starts_with(core::kGeneratedOutputPrefix))
        if (auto* row = owner_row(track.owner)) targets.push_back(row);
  }
  refresh_rows(std::move(refreshed));
  if (preview) {
    deferred_all_ = deferred_all_ || full;
    for (const auto* row : targets)
      if (row == root_.get()) deferred_all_ = true;
      else deferred_.insert(row->key.id);
    return result;
  }
  full = full || deferred_all_;
  for (const auto& id : deferred_)
    if (auto* row = owner_row(id)) targets.push_back(row);
  deferred_.clear();
  deferred_all_ = false;
  Reconcile state;
  state.sync = ++sync_;
  if (full) {
    state.pool(*root_, true);
    reconcile(*root_, state, true);
  } else {
    reconcile_owners(std::move(targets), state);
  }
  // Later entries are deeper or reconciled after their ancestors; removing
  // them first never touches a row an earlier removal already deleted.
  for (auto entry = state.parents.rbegin(); entry != state.parents.rend(); ++entry) {
    auto& [parent, count] = *entry;
    if (parent->children.size() <= count) continue;
    state.topology = true;
    const int first = static_cast<int>(count);
    const int last = static_cast<int>(parent->children.size()) - 1;
    beginRemoveRows(index_of(*parent), first, last);
    for (auto index = count; index < parent->children.size(); ++index) forget(*parent->children[index]);
    parent->children.erase(parent->children.begin() + first, parent->children.end());
    endRemoveRows();
  }
  // Blend sources are numbered by their place among the Blend's children.
  if (state.topology) {
    std::vector<const HierarchyRow*> sources;
    for (const auto& [parent, count] : state.parents)
      if (parent->key.kind == Kind::object && editor_.session.document().find_blend(parent->key.id))
        for (const auto& child : parent->children)
          if (child->key.kind == Kind::object) sources.push_back(child.get());
    refresh_rows(std::move(sources));
  }
  result.topology = state.topology;
  result.created = std::move(state.created);
  result.placed = std::move(state.placed);
  return result;
}

}  // namespace vecto::ui::windows
