#pragma once
// PASS-001: the hierarchy Place builds from a multichannel EXR with light passes.

#include "vecto/core/image_intent.hpp"

#include <optional>
#include <string>
#include <vector>

namespace vecto::core {

// Images linked to one EXR file by ImageIntent::pass, already sized to its display
// window. ImageCommands::place_images (CreationCommands::stage_render_passes) turns this into one group:
//   Render Passes (Group, Linear blend math)
//   ├─ Alpha (Mask, Premultiplied content, source: the hidden alpha image)
//   ├─ <alpha image> (hidden)
//   ├─ <light passes> (Add, Alpha Ignore)
//   ├─ <filter group> (Group, Add): its lighting (Add) under the filter (Multiply)
//   └─ Utility (Group, hidden): utility and unclassified passes
struct RenderPassPlacement final {
  struct Filter final {
    std::string name;
    ImageIntent filter;
    std::vector<ImageIntent> lighting;
  };
  std::string name{"Render Passes"};
  std::optional<ImageIntent> alpha;  // The beauty pass, read only for its coverage.
  std::vector<ImageIntent> light;
  std::vector<Filter> filters;
  std::vector<ImageIntent> utility;
};

class Document;
// The images of a Render Passes group: every image in its subtree shows a pass of one EXR
// source, and it holds only images, Masks and groups (at least two images). Empty when the
// group is not one; Beauty Pass Only takes such groups.
[[nodiscard]] std::vector<const ImageIntent*> render_pass_group_images(const Document&, const Uuid& group);

}  // namespace vecto::core
