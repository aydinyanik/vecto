// INSTANCE-002 evaluation copies: node records an Instance's overrides replace.
#include "vecto/core/document.hpp"
#include "vecto/core/appearance.hpp"
#include "vecto/core/document_intents.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/paint_layer.hpp"
#include "vecto/core/physics_constraint.hpp"
#include "vecto/core/physics_force.hpp"

#include <memory>
#include <type_traits>
#include <utility>

namespace vecto::core {

Document Document::with_node_overlay(std::shared_ptr<const detail::NodeOverlay> overlay) const {
  Document copy = *this;
  copy.node_overlay_ = std::move(overlay);
  return copy;
}

std::optional<detail::NodeOverlay::Record> Document::overlay_record(const Uuid& id) const {
  const auto* entry = index_ ? index_->object(id) : nullptr;
  if (!entry) return std::nullopt;
  detail::NodeOverlay::Record result{entry->kind, {}, nullptr};
  const auto copy = [&](const auto& stored) {
    auto value = std::make_shared<const std::decay_t<decltype(stored)>>(stored);
    result.object = value.get();
    result.value = std::move(value);
  };
  if (!visit_node(id, copy)) return std::nullopt;
  return result;
}

bool Document::copy_node_record(const Document& source, const Uuid& id) {
  bool copied = false;
  const auto assign = [&](auto& target) {
    if (const auto* value = source.find_node<std::decay_t<decltype(target)>>(id)) {
      target = *value;
      copied = true;
    }
  };
  return mutable_visit_node(id, assign) && copied;
}

std::shared_ptr<const ObjectAppearanceIntent> Document::overlay_appearance(const Uuid& owner) const {
  const auto* stored = appearance.appearance_of(owner);
  return stored ? std::make_shared<const ObjectAppearanceIntent>(*stored) : nullptr;
}

bool Document::copy_appearance_record(const Document& source, const Uuid& owner) {
  const auto* value = source.appearance.appearance_of(owner);
  auto* target = appearance.mutable_appearance_of(owner);
  if (!value || !target) return false;
  *target = *value;
  return true;
}

const ObjectAppearanceIntent* Document::overlaid_appearance(const Uuid& owner) const noexcept {
  if (!node_overlay_ || node_overlay_->appearances.empty()) return nullptr;
  const auto found = node_overlay_->appearances.find(owner);
  return found == node_overlay_->appearances.end() ? nullptr : found->second.get();
}

}  // namespace vecto::core
