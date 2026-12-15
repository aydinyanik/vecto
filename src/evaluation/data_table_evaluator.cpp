// Pinned Data Source tables of the evaluator (docs/features/data-sources.md 3.2, 10.1).
#include "vecto/core/data_table_store.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/evaluator.hpp"
#include "vecto/core/data_image_files.hpp"

#include <algorithm>

namespace vecto::core {

void RectangleEvaluator::set_data_tables(std::shared_ptr<const DataTableSnapshot> tables, const Document& document) {
  if (tables == data_tables_) return;
  // Sources whose revision differs (added, removed or reloaded) re-evaluate their readers only.
  std::vector<Uuid> changed;
  const auto revision = [](const DataTableSnapshot* snapshot, const Uuid& id) -> std::uint64_t {
    const auto* entry = snapshot ? snapshot->find(id) : nullptr;
    return entry ? entry->revision : 0;
  };
  if (tables)
    for (const auto& [id, entry] : tables->entries())
      if (revision(data_tables_.get(), id) != entry.revision) changed.push_back(id);
  if (data_tables_)
    for (const auto& [id, entry] : data_tables_->entries())
      if (!tables || !tables->find(id)) changed.push_back(id);
  // Images named by cells (6.4): a file that arrived, changed or went away re-evaluates every
  // reader of file names, so retained copies of cloned objects never keep the old picture.
  const auto images = [](const DataTableSnapshot* snapshot) { return snapshot ? snapshot->images() : nullptr; };
  const bool images_changed = images(data_tables_.get()) != images(tables.get());
  data_tables_ = std::move(tables);
  const auto invalidate = [&](const Uuid& owner) {
    if (!owner.empty() && std::ranges::find(pending_text_invalidations_, owner) == pending_text_invalidations_.end())
      pending_text_invalidations_.push_back(owner);
  };
  if (images_changed) {
    bool read{};
    for (const auto& use : data_image_uses(document)) {
      invalidate(use.reader);
      invalidate(use.image);
      read = true;
    }
    if (read) {
      // Both keep pixel pointers without an authored revision to compare.
      time_offset_cache_.reset();
      appearance_probe_cache_.reset();
    }
  }
  if (changed.empty()) return;
  for (const auto& readers : data_source_reader_index(document)) {
    if (std::ranges::find(changed, readers.source) == changed.end()) continue;
    for (const auto& owner : readers.owners) invalidate(owner);
  }
}

}  // namespace vecto::core
