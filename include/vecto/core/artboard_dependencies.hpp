#pragma once
#include "vecto/core/document_primitives.hpp"
#include <string>
#include <unordered_set>
namespace vecto::core {
class Document;
// Timed composition edges belong to independent clocks; output capture includes
// them, whereas a single clock's animation/graph/simulation scope excludes them.
std::unordered_set<Uuid> artboard_dependencies(const Document&, const Uuid&,
    bool include_compositions = true);
// Whether a clock's animation scope (artboard_dependencies(..., false) of its root) samples `owner`:
// an artboard in it, or an owner whose animation affects a node on one of them.
bool artboard_scope_includes(const Document&, const std::unordered_set<Uuid>& boards, const Uuid& owner);
}
