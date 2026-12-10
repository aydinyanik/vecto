#include "retained_scope_identities.hpp"
#include "skia_layer_3d_draw.hpp"

#include <algorithm>
#include <span>
#include <string_view>
#include <unordered_map>

namespace vecto::renderer {

void RetainedScopeIdentities::clear() noexcept {
  paint_identity_.reset();
  items_ = {};
  scopes_.clear();
}

void RetainedScopeIdentities::observe(const core::EvaluatedScene& scene,const Layer3DDrawProvider* layers) {
  const auto identity=layer_3d_presentation_identity(layers);
  if (identity==layer_identity_ && scene.paint_identity && scene.paint_identity == paint_identity_) return;
  layer_identity_=identity;
  const auto bodies=layer_3d_scope_identities(scene,layers);
  const bool same_list = !items_.empty() && items_.data() == scene.items.data() &&
      items_.size() == scene.items.size();
  const auto& next = scene.paint_scopes;
  // Scopes are matched by owner and item range in one hashed pass.
  std::unordered_map<std::string_view, std::vector<const Scope*>> by_owner;
  by_owner.reserve(scopes_.size());
  for (const auto& scope : scopes_) by_owner[scope.scope.owner.text()].push_back(&scope);
  std::vector<const Scope*> previous(next.size());
  // Changed scopes counted by first item, for the nested-scope test below.
  std::vector<std::size_t> changed_before(scene.items.size() + 2);
  for (std::size_t index = 0; index < next.size(); ++index) {
    const auto& scope = next[index];
    if (const auto found = by_owner.find(scope.owner.text()); found != by_owner.end())
      for (const auto* candidate : found->second)
        if (candidate->scope.begin == scope.begin && candidate->scope.end == scope.end &&
            candidate->scope.occurrence==scope.occurrence) previous[index] = candidate;
    const bool same = previous[index] && previous[index]->scope == scope;
    if (!same && scope.begin < scene.items.size()) ++changed_before[scope.begin + 1];
  }
  for (std::size_t item = 1; item < changed_before.size(); ++item) changed_before[item] += changed_before[item - 1];
  std::vector<Scope> scopes;
  scopes.reserve(next.size());
  for (std::size_t index = 0; index < next.size(); ++index) {
    const auto& scope = next[index];
    bool unchanged = previous[index] && scope.end <= items_.size() && scope.end <= scene.items.size() &&
        scope.begin < scope.end;
    // Paint scopes nest, so those inside [begin, end) are the ones starting there.
    // The scope's own filters and bounds are matched by the effect cache.
    if (unchanged) {
      const bool self_changed = !(previous[index]->scope == scope);
      unchanged = changed_before[scope.end] - changed_before[scope.begin] == (self_changed ? 1U : 0U);
    }
    unchanged = unchanged && previous[index]->bodies==bodies[index] && (same_list || std::ranges::equal(
        std::span{items_.data() + scope.begin, scope.end - scope.begin},
        std::span{scene.items.data() + scope.begin, scope.end - scope.begin},
        core::same_draw_item));
    scopes.push_back({scope, unchanged ? previous[index]->identity
                                       : std::make_shared<const std::uint8_t>(0),bodies[index]});
  }
  scopes_ = std::move(scopes);
  items_ = scene.items;
  paint_identity_ = scene.paint_identity;
}

std::shared_ptr<const std::uint8_t> RetainedScopeIdentities::identity(
    const core::EvaluatedScene& scene, std::size_t scope) const {
  if (!paint_identity_ || scene.paint_identity != paint_identity_ || scope >= scopes_.size() ||
      scope >= scene.paint_scopes.size() || scopes_[scope].scope.owner != scene.paint_scopes[scope].owner)
    return scene.paint_identity;
  return scopes_[scope].identity;
}

}  // namespace vecto::renderer
