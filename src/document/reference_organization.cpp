#include "vecto/core/references.hpp"
#include "vecto/core/document_algorithms.hpp"
#include <algorithm>
#include <map>
#include <set>
#include <tuple>

namespace vecto::core {
namespace {
auto use_key(const ReferenceUse& use) {
  return std::tuple{use.owner.text(), use.kind, use.slot, use.font_style};
}
}
bool valid_reference_organization(const ReferenceOrganization& value) {
  if (value.folders.size() > 4096 || value.placements.size() > 100000) return false;
  std::map<std::string, const ReferenceFolder*> folders;
  for (const auto& folder : value.folders) {
    if (!is_uuid_v7(folder.id.text()) || !folders.emplace(folder.id.text(), &folder).second ||
        folder.name.empty() || folder.name.size() > 1024 || !valid_utf8(folder.name) ||
        folder.color > 0xffffff || folder.order > 200000) return false;
  }
  for (const auto& folder : value.folders) {
    auto parent = folder.parent;
    for (unsigned depth = 0; parent; ++depth) {
      const auto found = folders.find(parent->text());
      if (depth >= 64 || parent == folder.id || found == folders.end()) return false;
      parent = found->second->parent;
    }
  }
  std::set<decltype(use_key(ReferenceUse{}))> uses;
  for (const auto& item : value.placements) {
    if (!is_uuid_v7(item.use.owner.text()) || item.use.kind < ReferenceKind::alembic || item.use.kind > ReferenceKind::gltf ||
        item.use.slot.size() > 32768 || item.use.font_style.size() > 1024 || !valid_utf8(item.use.slot) ||
        !valid_utf8(item.use.font_style) || !uses.insert(use_key(item.use)).second || item.order > 200000 ||
        (item.folder && !folders.contains(item.folder->text()))) return false;
  }
  return true;
}
bool Document::set_reference_organization(ReferenceOrganization value) {
  if (!valid_reference_organization(value)) return false;
  reference_organization_ = std::move(value);
  // No evaluation input changed. Keep geometry/cache revisions and pending
  // invalidation intact; equality/history track this project metadata.
  return true;
}
ReferenceOrganization resolved_reference_organization(const Document& document, const std::vector<ExternalReference>& rows) {
  const auto& saved = document.reference_organization();
  ReferenceOrganization result; result.folders = saved.folders;
  std::map<decltype(use_key(ReferenceUse{})), const ReferencePlacement*> placements;
  std::uint32_t next{};
  for (const auto& folder : saved.folders) next = std::max(next, folder.order + 1);
  for (const auto& item : saved.placements) {
    placements.emplace(use_key(item.use), &item); next = std::max(next, item.order + 1);
  }
  for (const auto& row : rows) {
    const ReferencePlacement* chosen{};
    for (const auto& use : row.uses) if (const auto found = placements.find(use_key(use)); found != placements.end()) {
      if (!chosen || found->second->order < chosen->order) chosen = found->second;
    }
    const auto order = chosen ? chosen->order : next++;
    for (const auto& use : row.uses) result.placements.push_back({use, chosen ? chosen->folder : std::nullopt, order});
  }
  return result;
}
} // namespace vecto::core
