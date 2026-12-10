#include "vecto/core/focus_blur_depth_source.hpp"

#include "vecto/core/appearance.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/effector_field_intent.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/focus_blur.hpp"

#include <cstddef>
#include <vector>

namespace vecto::core {
namespace {

std::vector<Uuid> ancestry(const Document& document, const Uuid& node) {
  std::vector<Uuid> chain;
  for (std::optional<Uuid> cursor{node}; cursor; cursor = document.parent_of(*cursor)) {
    chain.push_back(*cursor);
    if (chain.size() > 4096) {
      break;
    }
  }
  return chain;
}

// Depth (from the root) of the deepest common ancestor; -1 when unrelated.
int shared_depth(const std::vector<Uuid>& owner_chain, const std::vector<Uuid>& image_chain) {
  for (std::size_t index = 0; index < image_chain.size(); ++index) {
    for (std::size_t other = 0; other < owner_chain.size(); ++other) {
      if (image_chain[index] == owner_chain[other]) {
        return static_cast<int>(owner_chain.size() - other);
      }
    }
  }
  return -1;
}

}  // namespace

std::optional<Uuid> resolve_focus_blur_depth_source(const Document& document, const std::optional<Uuid>& authored,
                                                    const std::optional<Uuid>& owner) {
  if (authored) {
    return document.raster.find_image(*authored) ? authored : std::nullopt;
  }
  const auto owner_chain = owner ? ancestry(document, *owner) : std::vector<Uuid>{};
  std::optional<Uuid> best;
  int best_depth = -2;
  for (const auto& image : document.raster.images()) {
    if (!focus_blur_depth_pass_name(image.pass) || !document.object_of(image.id)) {
      continue;
    }
    const int depth = owner_chain.empty() ? -1 : shared_depth(owner_chain, ancestry(document, image.id));
    // Strictly greater keeps the first Image in document order on ties.
    if (depth > best_depth) {
      best = image.id;
      best_depth = depth;
    }
  }
  return best;
}

const FieldIntent* focus_blur_depth_ai_field(const Document& document, const std::optional<Uuid>& authored,
                                             const std::optional<Uuid>& owner) {
  if (authored) {
    const auto* field = document.find_field(*authored);
    return field && field->kind == FieldKind::depth_ai ? field : nullptr;
  }
  if (resolve_focus_blur_depth_source(document, std::nullopt, owner)) return nullptr;
  const auto owner_chain = owner ? ancestry(document, *owner) : std::vector<Uuid>{};
  const FieldIntent* best{};
  int best_depth = -2;
  for (const auto& field : document.fields()) {
    if (field.kind != FieldKind::depth_ai || !field.enabled || !field.image_reference) continue;
    if (!document.raster.find_image(*field.image_reference)) continue;
    const int depth = owner_chain.empty() ? -1 : shared_depth(owner_chain, ancestry(document, *field.image_reference));
    if (depth > best_depth) {
      best = &field;
      best_depth = depth;
    }
  }
  return best;
}

bool focus_blur_reads_depth_image(const Document& document, const Uuid& image) {
  for (const auto& definition : document.appearance.style_definitions()) {
    for (const auto& effect : definition.effects) {
      if (effect.type != EffectType::focus_blur || !effect.enabled) {
        continue;
      }
      if (effect.focus_blur_source) {
        if (*effect.focus_blur_source == image) {
          return true;
        }
        continue;
      }
      for (const auto& owner : document.appearance.style_owners(definition.id)) {
        if (resolve_focus_blur_depth_source(document, std::nullopt, owner) == image) {
          return true;
        }
      }
    }
  }
  return false;
}

}  // namespace vecto::core
