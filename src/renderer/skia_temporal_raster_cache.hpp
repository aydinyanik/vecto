#pragma once
#include "include/core/SkImage.h"
#include "include/core/SkRefCnt.h"
#include <memory>
#include <optional>
#include <string>
#include <vector>

class SkCanvas;
namespace vecto::core { struct DrawItem; }
namespace vecto::renderer::detail {
// Per-frame analysis rasters derived from one evaluated temporal input. A sliding
// window of neighbouring frames computes each frame's analysis once and reuses it
// while that frame stays in the window. Entries match by the producer's identity
// (every setting that affects the analysis) and the complete evaluated input, so
// a seek and sequential playback produce the same pixels. Byte-bounded LRU charged
// to the shared playback ledger, like the evaluated flow cache.
[[nodiscard]] std::optional<std::vector<sk_sp<SkImage>>> find_temporal_rasters(SkCanvas&,
    const std::string& identity, const std::shared_ptr<const core::DrawItem>& input);
void store_temporal_rasters(SkCanvas&, std::string identity, std::shared_ptr<const core::DrawItem> input,
    std::vector<sk_sp<SkImage>> rasters);
void clear_temporal_raster_cache() noexcept;
} // namespace vecto::renderer::detail
