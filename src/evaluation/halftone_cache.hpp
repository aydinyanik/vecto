#pragma once
#include "vecto/core/evaluator.hpp"
#include <algorithm>
#include <utility>

namespace vecto::core {
// Per-evaluator, bounded disposable work. Source publication is still checked by
// the appearance resolver; document revisions alone never validate pixel data.
struct HalftoneEvaluationCache {
  struct Entry {
    Uuid document, generator;
    double width{}, height{}, spacing{}, offset{};
    AffineTransform world;
    std::vector<Point> anchors, positions;
    std::vector<Color> colors;
    HalftoneChannel channel{};
    bool invert{};
    std::vector<double> inputs, responses;
    std::vector<std::size_t> input_indices;
    std::vector<SplineProfilePoint> profile;
  };
  std::vector<std::shared_ptr<Entry>> entries;
  // One reusable population, not a full draw snapshot per cached generator.
  // Records are overwritten before publication; no evaluated state becomes intent.
  std::vector<DrawItem> records;
  std::vector<DrawItem> take_records(std::size_t count) {
    if (records.capacity() > count*2) records = std::vector<DrawItem>{};
    return std::exchange(records, {});
  }
  void recycle(EvaluatedSharedVector<DrawItem>& items) {
    if (items.size() >= 1024 && items.size() <= 65536 &&
        std::ranges::all_of(items.view(), [](const auto& item) { return item.halftone_mark; }))
      records.swap(items.edit());
  }
  std::shared_ptr<Entry> get(const Uuid& document, const Uuid& generator) {
    for (const auto& entry : entries)
      if (entry->document == document && entry->generator == generator) return entry;
    if (entries.size() == 8) entries.erase(entries.begin());
    auto entry = std::make_shared<Entry>();
    entry->document = document; entry->generator = generator;
    entries.push_back(entry);
    return entry;
  }
};
}
