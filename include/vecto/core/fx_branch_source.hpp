#pragma once

#include "vecto/core/document_value_types.hpp"
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace vecto::core {
class Document;
// A source names a particular use of a shared Style, never an arbitrary owner.
// Its stable identity is used by ordinary optional-reference animation tracks.
struct FxBranchSource final {
  Uuid id, owner, definition, group;
  friend bool operator==(const FxBranchSource&, const FxBranchSource&) = default;
};
// A viewer request for one FX stage capture, never authored. `input` captures what
// the stage receives: the same branch with that stage (and a group's children) left out.
struct FxStagePreviewSource final {
  FxBranchSource stage;
  bool input{};
  friend bool operator==(const FxStagePreviewSource&, const FxStagePreviewSource&) = default;
};
struct FxBranchCapturePlan final {
  std::vector<Uuid> effects;
  std::vector<Uuid> dependencies;
  std::vector<Uuid> scaffold_groups, mask_targets;
};
[[nodiscard]] bool valid_fx_branch_source(const Document&, const FxBranchSource&) noexcept;
[[nodiscard]] FxBranchCapturePlan fx_branch_capture_plan(const Document&, const FxBranchSource&, bool retained_keys);
[[nodiscard]] std::string fx_branch_source_name(const Document&, const FxBranchSource&);
[[nodiscard]] bool remap_copied_fx_branch_sources(Document&, const Document&,
    std::unordered_map<std::string,Uuid>& nodes,
    const std::unordered_map<std::string,std::unordered_map<std::string,Uuid>>& components);
} // namespace vecto::core
