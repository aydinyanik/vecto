#pragma once
#include "vecto/core/spatial_viewport.hpp"

namespace vecto::core {
struct AlembicMarkerLine final { Point first, second; Color color; }; // Workspace coordinates, overlay only.
[[nodiscard]] std::vector<AlembicMarkerLine> alembic_selection_markers(const Document&, const Uuid& artboard,
    const CameraView&, std::span<const Uuid> selection, const CanvasProjection&);
} // namespace vecto::core
