#include "vecto/core/path_point_graph.hpp"

#include "vecto/core/document.hpp"
#include "vecto/core/document_intents.hpp"
#include "vecto/core/node_graph.hpp"

#include <algorithm>
#include <cstddef>
#include <unordered_map>
#include <unordered_set>

namespace vecto::core {
namespace {
constexpr double kPathPointGraphLimit = 10'000'000;
constexpr std::array<std::string_view, 3> kFieldLabels{"Position", "In Handle", "Out Handle"};
GraphWriteProperty point_socket(const Uuid& anchor, std::size_t index, std::size_t field) {
  GraphWriteProperty spec;
  spec.id = path_point_graph_property(anchor, kPathPointGraphFields[field]);
  spec.label = "Point " + std::to_string(index + 1) + " · " + std::string(kFieldLabels[field]);
  spec.minimum = -kPathPointGraphLimit;
  spec.maximum = kPathPointGraphLimit;
  spec.type = AnimationValueType::number;
  spec.second = spec.id + ".y";
  spec.group = "Path Points";
  return spec;
}
}  // namespace

std::string path_point_graph_property(const Uuid& anchor, std::string_view field) {
  return std::string(kPathPointGraphScope) + anchor.text() + "." + std::string(field);
}

void append_path_point_graph_properties(const Document& doc, const Uuid& owner, const std::vector<std::string_view>* candidates,
                                        std::vector<GraphWriteProperty>& out) {
  const auto* path = doc.find_path(owner);
  if (!path) return;
  if (!candidates) {
    std::size_t index{};
    for (const auto& contour : path->contours)
      for (const auto& anchor : contour.anchors) {
        for (std::size_t field = 0; field < kPathPointGraphFields.size(); ++field) out.push_back(point_socket(anchor.id, index, field));
        ++index;
      }
    return;
  }
  // Targeted lookups name few sockets: parse each candidate instead of listing every anchor.
  std::unordered_map<Uuid, std::size_t> indices;
  std::unordered_set<std::string> emitted;
  for (const auto candidate : *candidates) {
    if (!candidate.starts_with(kPathPointGraphScope)) continue;
    auto rest = candidate.substr(kPathPointGraphScope.size());
    for (const std::string_view suffix : {".x", ".y"})
      if (rest.ends_with(suffix)) { rest.remove_suffix(suffix.size()); break; }
    const auto dot = rest.find('.');
    if (dot == std::string_view::npos) continue;
    const auto field = std::ranges::find(kPathPointGraphFields, rest.substr(dot + 1));
    if (field == kPathPointGraphFields.end()) continue;
    if (indices.empty()) {  // anchor id -> its index, built once per lookup (O(1) per candidate after)
      std::size_t index{};
      for (const auto& contour : path->contours)
        for (const auto& a : contour.anchors) indices.emplace(a.id, index++);
    }
    const Uuid anchor{std::string(rest.substr(0, dot))};
    const auto at = indices.find(anchor);
    if (at == indices.end()) continue;
    auto spec = point_socket(anchor, at->second, std::size_t(field - kPathPointGraphFields.begin()));
    if (emitted.insert(spec.id).second) out.push_back(std::move(spec));
  }
}
}  // namespace vecto::core
