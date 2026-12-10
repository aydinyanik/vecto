#pragma once
#include <cstddef>
#include <cstdint>
#include <vector>

namespace vecto::core {
struct CanvasIsolation;
class Document;
struct DrawItem;
struct EvaluatedBranch;
struct EvaluatedScene;
struct Uuid;

// Publish a root's items, occurrences and editing proxies in the same index space.
std::uint64_t publish_root_branch(const CanvasIsolation& isolation, const Document& document,
    const Uuid& root, EvaluatedBranch branch, EvaluatedScene& scene,
    std::vector<DrawItem>& items, std::size_t begin);
void publish_root_items(EvaluatedScene& scene, std::vector<DrawItem> items);
}  // namespace vecto::core
