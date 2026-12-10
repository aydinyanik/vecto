#pragma once
#include "inflate_prepared_path.hpp"
#include "vecto/core/specialized_deformer_intents.hpp"
#include <type_traits>

namespace vecto::core {
// Reference preparation depends on canonical source/provenance and tension,
// never on field/remap values. Keep it across ordinary edits.
struct InflatePreparedCache final {
  static constexpr std::size_t max_entries=64, max_bytes=8*1024*1024;
  struct Entry {
    std::shared_ptr<const InflatePreparedPath> path;
    std::size_t bytes{}, output_bytes{};
    std::array<double,2> output_parameters{};
    std::shared_ptr<const CanonicalPath> output{};
  };
  std::vector<Entry> entries;
  std::size_t bytes{};

  static std::size_t storage(const auto& values) {
    return values.capacity()*sizeof(typename std::decay_t<decltype(values)>::value_type);
  }
  static std::size_t retained_path_bytes(const CanonicalPath& input) {
    std::size_t result=sizeof(input)+storage(input.elements)+storage(input.cubic_sources)+
        storage(input.selections)+storage(input.point_anchors);
    for (const auto& member:input.selections)
      result+=member.selection.owner.text().capacity()+member.selection.key.capacity();
    for (const auto& anchor:input.point_anchors) result+=anchor.anchor.text().capacity();
    return result;
  }
  static std::size_t retained_bytes(const InflatePreparedPath& path) {
    std::size_t result=sizeof(path)+retained_path_bytes(*path.input)+storage(path.skins)+
        storage(path.arc_length.contours)+storage(path.reference.overlaps);
    for (const auto& contour:path.arc_length.contours) {
      result+=storage(contour.segments);
      for (const auto& segment:contour.segments) result+=storage(segment.leaves);
    }
    for (const auto& skin:path.skins) {
      result+=storage(skin.rest)+storage(skin.target)+storage(skin.normals)+storage(skin.neutral)+
          storage(skin.clearance_normals)+storage(skin.drive)+storage(skin.parameters)+
          storage(skin.inward_limit)+storage(skin.outward_limit)+storage(skin.gradient_norm)+
           storage(skin.clearance)+storage(skin.clearance_active)+storage(skin.sources);
      if (skin.elastic) result+=sizeof(*skin.elastic)+storage(skin.elastic->reciprocal)+
          storage(skin.elastic->upper)+storage(skin.elastic->correction);
    }
    for (const auto& row:path.reference.overlaps) result+=storage(row);
    return result;
  }

  std::shared_ptr<const InflatePreparedPath> get(
      const std::shared_ptr<const CanonicalPath>& input, double tension) {
    const auto found=std::ranges::find_if(entries,[&](const auto& entry) {
      return entry.path->tension==tension &&
          (entry.path->input==input || *entry.path->input==*input);
    });
    if (found!=entries.end()) {
      auto entry=*found;
      entries.erase(found); entries.push_back(entry);
      return entry.path;
    }
    auto path=prepare_inflate_path(input,tension);
    if (path->warning || !path->reference.valid) return path;
    const auto size=retained_bytes(*path);
    if (size>max_bytes) return path;
    while (!entries.empty() && (entries.size()>=max_entries || bytes+size>max_bytes)) {
      bytes-=entries.front().bytes; entries.erase(entries.begin());
    }
    entries.push_back({path,size}); bytes+=size;
    return path;
  }

  static std::array<double,2> output_parameters(const InflateIntent& intent) {
    return {intent.amount,intent.area};
  }
  std::shared_ptr<const CanonicalPath> output(
      const std::shared_ptr<const InflatePreparedPath>& path,const InflateIntent& intent) const {
    const auto found=std::ranges::find_if(entries,[&](const auto& entry) { return entry.path==path; });
    return found!=entries.end() && found->output_parameters==output_parameters(intent) ? found->output : nullptr;
  }
  // Only callers with no primary/component force field may retain this result.
  // Strength is an output blend and deliberately does not invalidate the skin.
  void retain_output(const std::shared_ptr<const InflatePreparedPath>& path,
      const InflateIntent& intent,const std::shared_ptr<const CanonicalPath>& output) {
    const auto found=std::ranges::find_if(entries,[&](const auto& entry) { return entry.path==path; });
    if (found==entries.end()) return;
    const auto size=retained_path_bytes(*output);
    if (found->bytes-found->output_bytes+size>max_bytes) return;
    auto entry=*found;
    bytes-=entry.bytes; entries.erase(found);
    entry.bytes=entry.bytes-entry.output_bytes+size; entry.output_bytes=size;
    entry.output=output; entry.output_parameters=output_parameters(intent);
    while (!entries.empty() && bytes+entry.bytes>max_bytes) {
      bytes-=entries.front().bytes; entries.erase(entries.begin());
    }
    entries.push_back(std::move(entry)); bytes+=entries.back().bytes;
  }
};
} // namespace vecto::core
