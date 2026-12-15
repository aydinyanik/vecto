#include "vecto/core/evaluator.hpp"
#include "vecto/core/dimension.hpp"
#include "dependency_index.hpp"
#include <algorithm>
#include <string_view>
#include <unordered_set>

namespace vecto::core {

void RectangleEvaluator::prune_to(const Document& document, const std::vector<Uuid>* changed,
                                  std::uint64_t changed_since) {
  // A restored history snapshot carries its own last-change list, not the
  // difference from the displayed snapshot. Revisit the hierarchy while reusing
  // matching immutable geometry; a targeted update can otherwise leave stale text.
  // Saved/history snapshots can reuse a document ID and render revision while
  // containing a different hierarchy. Their old playback bodies are not valid.
  // `changed`, everything that differs from the source this evaluator last sampled (at
  // `changed_since`), makes the restore an ordinary edit instead: subtree caches stay, the
  // frame revision stays monotonic and samples are compared by value.
  const bool incremental = changed && animation_document_ && animation_document_->id() == document.id() &&
      animation_source_revision_ == changed_since;
  // A known history delta that only changes non-rendered metadata can keep
  // playback. Unknown restores and same-revision sibling snapshots still clear:
  // equal revision numbers alone do not establish equal content.
  const bool unrendered_restore = changed && changed_since != document.mutation_revision() &&
      playback_document_id_ == document.id().text() &&
      playback_source_revision_ == changed_since && playback_render_revision_ == document.render_revision();
  if (!unrendered_restore) invalidate_playback_cache();
  ++playback_restore_epoch_;
  structural_revision_ = 0;
  if (dependency_index_) dependency_index_->reset();
  graph_samples_.clear();
  fx_graph_values_.clear();
  pose_samples_.clear();
  pose_writes_.clear();
  workspace_revision_ = 0;  // background previews are relative to the replaced history
  physics_definitions_document_.clear(); // recompile from the restored source
  physics_particle_cache_.reset();
  trim_frame_ = 0.0;
  if (incremental) {
    invalidate_owners(*changed);
  } else {
    document_revision_ = 0;
    animation_document_.reset();
    animation_samples_.clear();
    animation_source_revision_ = 0;
    subtree_cache_.clear();
    clone_member_cache_.clear();
    instance_overlays_.clear();
    root_modifier_cache_.clear();
  }
  prune_removed(document);
}

void RectangleEvaluator::prune_removed(const Document& document) {
  std::erase_if(blend_last_valid_, [&](const auto& item) {
    return !document.find_blend(Uuid{item.first});
  });
  std::erase_if(image_pixels_, [&](const auto& item) {
    return std::ranges::none_of(document.raster.images(), [&](const auto& image) { return image_source_key(image) == item.first; });
  });
  prune_sound_audio(document);
  std::unordered_set<std::string_view> path_owners;
  for (const auto& primitive : document.primitives()) path_owners.insert(primitive.id.text());
  for (const auto& path : document.paths()) path_owners.insert(path.id.text());
  paths_.erase_if([&](const auto&, const auto& entry) { return !path_owners.contains(entry.owner); });
  std::erase_if(active_text_shapes_, [&](const auto& item) {
    return !document.find_text(item.first.text) && !dimension_of(document, item.first.text);
  });
  for (auto item = text_cache_.begin(); item != text_cache_.end();) {
    const bool active = std::ranges::any_of(active_text_shapes_, [&](const auto& shape) {
      return shape.second == item->first;
    });
    if (!active) {
      text_cache_bytes_ -= item->second.bytes;
      item = text_cache_.erase(item);
    } else {
      ++item;
    }
  }
  bend_cache_.erase_if([&](const auto&, const auto& entry) {
    return entry.value.input.expired() || !document.find_bend(Uuid{entry.owner});
  });
  std::erase_if(bend_last_valid_, [&](const auto& item) {
    const auto separator = item.first.find('|');
    return separator == std::string::npos ||
        document.find_bend(Uuid{item.first.substr(0, separator)}) == nullptr;
  });
  boolean_cache_.erase_if([](const auto&, const auto& entry) { return !entry.value.output; });
  std::erase_if(boolean_last_valid_, [&](const auto& item) {
    const auto separator = item.first.find('|');
    return separator == std::string::npos ||
        document.find_boolean(Uuid{item.first.substr(0, separator)}) == nullptr;
  });
  std::erase_if(active_boolean_fingerprints_, [&](const auto& item) {
    return !document.contains_node(item.first);
  });
  generate_cache_.erase_if([&](const auto&, const auto& entry) {
    return !document.find_generate_modifier(Uuid{entry.owner});
  });
  totals_.text_cache_bytes = text_cache_bytes_;
}

void RectangleEvaluator::drop_removed_subtrees(const Document& document) {
  for (auto entry = subtree_cache_.begin(); entry != subtree_cache_.end();) {
    if (document.contains_node(entry->first)) {
      ++entry;
    } else {
      instance_overlays_.drop_replays(entry->first);
      entry = subtree_cache_.erase(entry);
    }
  }
  std::erase_if(clone_member_cache_, [&](const auto& item) { return !document.contains_node(item.first); });
}

}  // namespace vecto::core
