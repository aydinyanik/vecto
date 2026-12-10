#include "rig_pose_layer.hpp"

#include "vecto/core/authored_property.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/object_constraint.hpp"
#include "vecto/core/rig_poses.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace vecto::core {
namespace {

std::string key_of(const Uuid& owner, std::string_view property) { return owner.text() + '\n' + std::string(property); }

// An address without allocation, for the per-frame lookups.
struct Address final {
  Uuid owner;
  std::string_view property;
  friend bool operator==(const Address&, const Address&) = default;
};
struct AddressHash final {
  std::size_t operator()(const Address& address) const noexcept {
    return std::hash<Uuid>{}(address.owner) * 1099511628211ull ^ std::hash<std::string_view>{}(address.property);
  }
};

// Poses act within their tag owner's hierarchy; a value whose object left it stays dormant.
bool in_pose_scope(const Document& doc, const Uuid& root, const Uuid& id) {
  std::size_t depth{};
  for (auto cursor = std::optional{id}; cursor && depth < 4096; cursor = doc.parent_of(*cursor), ++depth)
    if (*cursor == root) return true;
  return false;
}

// The active poses that store one address: their weights and values, and their pose indices.
struct Contributions final {
  std::vector<std::pair<double, const AnimationValue*>> values;
  std::vector<std::size_t> poses;
};

// Neutral-relative continuous blend of one address.
std::optional<AnimationValue> blend_continuous(RigPoseBlend blend, const AnimationValue& incoming,
                                               const AnimationValue& neutral,
                                               const std::vector<std::pair<double, const AnimationValue*>>& poses) {
  if (const auto* base = std::get_if<double>(&incoming)) {
    const auto* n = std::get_if<double>(&neutral);
    if (!n) return std::nullopt;
    double result = *base;
    if (blend == RigPoseBlend::multiply && std::abs(*n) > 1e-12) {
      // Factors relative to Neutral; a sign flip has no factor and adds instead.
      double factor = 1, added = 0;
      for (const auto& [weight, value] : poses) {
        const auto* p = std::get_if<double>(value);
        if (!p) continue;
        const double ratio = *p / *n;
        if (ratio > 0) factor *= std::pow(ratio, weight);
        else added += weight * (*p - *n);
      }
      result = result * factor + added;
    } else {
      for (const auto& [weight, value] : poses)
        if (const auto* p = std::get_if<double>(value)) result += weight * (*p - *n);
    }
    return result;
  }
  if (const auto* base = std::get_if<std::int64_t>(&incoming)) {
    const auto* n = std::get_if<std::int64_t>(&neutral);
    if (!n) return std::nullopt;
    double result = double(*base);
    for (const auto& [weight, value] : poses) {
      if (const auto* p = std::get_if<std::int64_t>(value)) {
        if ((*n > 0 && *p < (std::numeric_limits<std::int64_t>::min)() + *n) ||
            (*n < 0 && *p > (std::numeric_limits<std::int64_t>::max)() + *n))
          return std::nullopt;
        result += weight * double(*p - *n);
      }
    }
    const double rounded = std::round(result);
    if (!std::isfinite(rounded) || rounded < -0x1p63 || rounded >= 0x1p63)
      return std::nullopt;
    return static_cast<std::int64_t>(rounded);
  }
  if (const auto* base = std::get_if<Color>(&incoming)) {
    const auto* n = std::get_if<Color>(&neutral);
    if (!n) return std::nullopt;
    auto result = *base;
    for (const auto& [weight, value] : poses) {
      const auto* stored = std::get_if<Color>(value);
      if (!stored) continue;
      const auto& color = *stored;
      result.red += weight * (color.red - n->red);
      result.green += weight * (color.green - n->green);
      result.blue += weight * (color.blue - n->blue);
      result.alpha += weight * (color.alpha - n->alpha);
    }
    result.alpha = std::clamp(result.alpha, 0.0, 1.0);
    return result;
  }
  return std::nullopt;
}

}  // namespace

std::vector<AnimationSample> rig_pose_samples(const Document& sampled) {
  // Final values per address; later tags read earlier tags' results.
  std::vector<AnimationSample> written;
  std::unordered_map<std::string, std::size_t> index;
  for (const auto& stack : sampled.object_constraints.all())
    for (const auto& tag : stack.tags) {
      if (tag.kind != ObjectConstraintKind::poses || !tag.enabled || tag.strength <= 0 || tag.poses.poses.empty())
        continue;
      std::vector<double> weights;
      double total = 0;
      for (const auto& pose : tag.poses.poses) total += weights.emplace_back(std::clamp(pose.weight, 0.0, 1.0));
      if (total <= 0) continue;
      const double scale = (total > 1 ? 1 / total : 1) * std::clamp(tag.strength, 0.0, 1.0);
      for (auto& weight : weights) weight *= scale;
      const double residual = std::max(0.0, 1 - total * scale);
      // Each address the active poses change, with its contributions, in Neutral order;
      // only those addresses are hashed (Neutral may hold thousands).
      std::unordered_map<Address, Contributions, AddressHash> active;
      for (std::size_t p = 0; p < tag.poses.poses.size(); ++p) {
        if (weights[p] <= 0) continue;
        for (const auto& value : tag.poses.poses[p].values) {
          auto& stored = active[{value.owner, value.property}];
          stored.values.emplace_back(weights[p], &value.value);
          stored.poses.push_back(p);
        }
      }
      for (const auto& entry : tag.poses.neutral) {
        const auto contribution = active.find({entry.owner, entry.property});
        if (contribution == active.end()) continue;
        if (!in_pose_scope(sampled, stack.owner, entry.owner)) continue;
        const auto& stored = contribution->second;
        const auto& poses = stored.values;
        const auto key = key_of(entry.owner, entry.property);
        const auto previous = index.find(key);
        auto binding = previous != index.end() ? written[previous->second].binding : bind_authored_property(entry.property);
        if (!binding) continue;
        const auto incoming = previous != index.end() ? std::optional{written[previous->second].value}
                                                      : bound_value(binding, sampled, entry.owner);
        if (!incoming) continue;
        std::optional<AnimationValue> result;
        const auto blend = rig_pose_blend(entry.property);
        if (blend == RigPoseBlend::step || std::holds_alternative<bool>(*incoming) ||
            std::holds_alternative<std::string>(*incoming)) {
          // The largest weight wins; Neutral (the residual) keeps the incoming value, as
          // does a pose that leaves this value at Neutral (captures are sparse).
          double best = residual;
          // A pose wins a tie with Neutral (it switches at 50%, as Apply does); ties
          // between poses go to the earlier one.
          bool neutral_best = true;
          std::size_t next = 0;  // the next stored contribution, in pose order
          for (std::size_t p = 0; p < weights.size(); ++p) {
            if (weights[p] <= 0) continue;
            const bool stores = next < stored.poses.size() && stored.poses[next] == p;
            const auto* value = stores ? poses[next++].second : nullptr;
            if (value && value->index() != incoming->index()) continue;
            if (weights[p] > best || (neutral_best && weights[p] >= best)) {
              best = weights[p];
              neutral_best = false;
              result = value ? std::optional{*value} : std::nullopt;
            }
          }
        } else {
          result = blend_continuous(blend, *incoming, entry.value, poses);
        }
        if (!result || !rig_pose_value_differs(*result, *incoming)) continue;
        if (previous != index.end()) {
          written[previous->second].value = std::move(*result);
        } else {
          index.emplace(key, written.size());
          written.push_back({{}, entry.owner, entry.property, std::move(*result), binding});
        }
      }
    }
  return written;
}

std::vector<AnimationSample> apply_rig_poses(Document& sampled, std::uint64_t revision) {
  auto written = rig_pose_samples(sampled);
  if (!written.empty()) apply_animation_samples(sampled, written, revision, {});
  return written;
}

}  // namespace vecto::core
