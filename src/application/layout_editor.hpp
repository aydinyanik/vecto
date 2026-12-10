#pragma once
#include "vecto/core/editor_types.hpp"
#include "vecto/core/layout.hpp"
namespace vecto::core {
Rect capture_layout_frame(const Document&, const Uuid&);
void prepare_layout_enrollment(Document&, const std::vector<Uuid>&, const HierarchyTarget&);
}
