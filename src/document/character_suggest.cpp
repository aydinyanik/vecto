// Suggest Chains (vecto/core/character_suggest.hpp).
#include "vecto/core/character_suggest.hpp"

#include "vecto/core/bone.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/document_intents.hpp"
#include "vecto/core/object_constraint.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <deque>
#include <limits>
#include <map>
#include <unordered_map>
#include <unordered_set>

namespace vecto::core {
namespace {

struct Part final {
  std::optional<Uuid> parent;  // the nearest candidate ancestor
  std::vector<Uuid> children;  // candidate children, in hierarchy order
  RigNameMeaning meaning;
  Point pivot{}, end{};        // world; `end` is a Bone's tip, else the pivot
  std::size_t depth{};
};

struct Run final {
  std::vector<Uuid> parts;
  CharacterChainSource source{CharacterChainSource::structure};
  std::string label, qualifier;
  RigSide side{RigSide::none};
};

std::string label_of(const Part& part) { return part.meaning.group ? part.meaning.group->chain : std::string{}; }

std::string title(std::string_view word) {
  std::string result(word);
  bool start = true;
  for (auto& c : result) {
    if (start) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    start = c == ' ';
  }
  return result;
}

class Suggester final {
 public:
  Suggester(const Document& document, const Uuid& owner, const RigSynonyms& synonyms)
      : document_(document), owner_(owner), synonyms_(synonyms) {}

  CharacterSuggestion suggest() {
    CharacterSuggestion result;
    result.definition.owner = owner_;
    collect();
    if (order_.empty()) return result;
    find_root();
    claim_ik_chains();
    walk();
    label_by_placement();
    assign_sides();
    qualify_legs();
    name(result);
    return result;
  }

 private:
  void collect() {
    order_ = character_candidate_parts(document_, owner_);
    bones_ = !order_.empty() && bone_of(document_, order_.front());
    const std::unordered_set<Uuid> candidates(order_.begin(), order_.end());
    for (const auto& id : order_) {
      auto& part = parts_[id];
      part.meaning = rig_name_meaning(document_.name_of(id), synonyms_);
      const auto matrix = document_.world_matrix(id);
      part.pivot = matrix ? transform_point(*matrix, {}) : Point{};
      part.end = part.pivot;
      if (const auto* bone = bone_of(document_, id); bone && matrix) part.end = transform_point(*matrix, {bone->length, 0});
      for (auto at = document_.parent_of(id); at && *at != owner_; at = document_.parent_of(*at)) {
        ++part.depth;
        if (!part.parent && candidates.contains(*at)) part.parent = *at;
      }
    }
    for (const auto& id : order_)
      if (const auto& parent = parts_[id].parent) parts_[*parent].children.push_back(id);
    for (const auto& id : order_) {
      top_ = std::min(top_, std::min(parts_[id].pivot.y, parts_[id].end.y));
      ground_ = std::max(ground_, std::max(parts_[id].pivot.y, parts_[id].end.y));
    }
  }

  bool meaningful(const Uuid& id) const {
    const auto& meaning = parts_.at(id).meaning;
    return meaning.group || meaning.side != RigSide::none;
  }

  // Candidate children that continue the rig: without Bones, a group's own artwork (a
  // leaf with a name that means nothing) is not a part unless all children are leaves.
  std::vector<Uuid> continuing(const Uuid& id) const {
    const auto& kids = parts_.at(id).children;
    if (bones_) return kids;
    std::vector<Uuid> kept;
    for (const auto& kid : kids)
      if (!parts_.at(kid).children.empty() || meaningful(kid)) kept.push_back(kid);
    if (!kept.empty()) return kept;
    return kids.size() >= 2 ? kids : std::vector<Uuid>{};
  }

  std::vector<Uuid> tops() const {
    std::vector<Uuid> result;
    for (const auto& id : order_)
      if (!parts_.at(id).parent) result.push_back(id);
    return result;
  }

  void find_root() {
    // A part named as the root (hips, pelvis, chassis), the shallowest first.
    for (const auto& id : order_)
      if (label_of(parts_[id]) == "root" && (!root_ || parts_[id].depth < parts_[*root_].depth)) root_ = id;
    if (root_) return;
    const auto top = tops();
    if (top.size() != 1) return;  // several top parts: the character's root object moves it
    auto at = top.front();
    while (continuing(at).size() == 1) at = continuing(at).front();
    root_ = continuing(at).empty() ? top.front() : at;
  }

  void claim_ik_chains() {
    for (const auto& stack : document_.object_constraints.all()) {
      if (!parts_.contains(stack.owner)) continue;
      for (const auto& tag : stack.tags) {
        if (tag.kind != ObjectConstraintKind::ik_chain || tag.ik.end_bone.empty()) continue;
        auto bones = rig_chain_bones(document_, stack.owner, tag.ik.end_bone);
        if (bones.empty() || std::ranges::any_of(bones, [&](const Uuid& id) { return claimed_.contains(id) || !parts_.contains(id); }))
          continue;
        // The parts the chain carries below its end (a hand, a foot and its toe).
        while (continuing(bones.back()).size() == 1 && !claimed_.contains(continuing(bones.back()).front()) &&
               bones.size() < kMaximumCharacterChainParts)
          bones.push_back(continuing(bones.back()).front());
        for (const auto& id : bones) claimed_.insert(id);
        ik_runs_.push_back({bones, CharacterChainSource::ik_chain, {}, {}, RigSide::none});
      }
    }
  }

  const Run* ik_run_starting(const Uuid& id) const {
    const auto found = std::ranges::find_if(ik_runs_, [&](const Run& run) { return run.parts.front() == id; });
    return found == ik_runs_.end() ? nullptr : &*found;
  }

  void walk() {
    std::deque<Uuid> pending;
    std::unordered_set<Uuid> above_root;
    if (root_) {
      for (auto at = parts_[*root_].parent; at; at = parts_[*at].parent) above_root.insert(*at);
      for (const auto& id : continuing(*root_)) pending.push_back(id);
    }
    for (const auto& id : tops())
      if (id != root_ && !above_root.contains(id)) pending.push_back(id);
    std::unordered_set<Uuid> visited;
    std::vector<Run> structural;
    std::vector<std::size_t> reached_ik;
    while (!pending.empty()) {
      const auto start = pending.front();
      pending.pop_front();
      if (visited.contains(start)) continue;
      Run run;
      if (const auto* ik = ik_run_starting(start)) {
        run = *ik;
        reached_ik.push_back(static_cast<std::size_t>(ik - ik_runs_.data()));
      } else if (claimed_.contains(start)) {
        continue;
      } else {
        run.parts.push_back(start);
        while (run.parts.size() < kMaximumCharacterChainParts && continuing(run.parts.back()).size() == 1 &&
               !claimed_.contains(continuing(run.parts.back()).front()))
          run.parts.push_back(continuing(run.parts.back()).front());
      }
      for (const auto& id : run.parts) visited.insert(id);
      for (const auto& id : continuing(run.parts.back())) pending.push_back(id);
      if (run.source == CharacterChainSource::ik_chain) runs_.push_back(std::move(run));
      else for (auto& piece : split_by_names(std::move(run))) runs_.push_back(std::move(piece));
    }
    // IK chains outside the walked hierarchy still count.
    for (std::size_t i = 0; i < ik_runs_.size(); ++i)
      if (std::ranges::find(reached_ik, i) == reached_ik.end()) runs_.push_back(ik_runs_[i]);
    for (auto& run : runs_) describe(run);
    merge_into_ik_chains();
  }

  // Splits a run where its parts' names change meaning ("spine, chest, neck, head").
  std::vector<Run> split_by_names(Run run) const {
    std::vector<std::string> labels;
    for (const auto& id : run.parts) labels.push_back(label_of(parts_.at(id)));
    // Unnamed parts join the named part before them (or after, at the start).
    for (std::size_t i = 1; i < labels.size(); ++i) if (labels[i].empty()) labels[i] = labels[i - 1];
    for (std::size_t i = labels.size(); i-- > 1;) if (labels[i - 1].empty()) labels[i - 1] = labels[i];
    std::vector<Run> pieces;
    for (std::size_t i = 0; i < run.parts.size(); ++i) {
      if (i == 0 || labels[i] != labels[i - 1]) pieces.push_back({{}, run.source, {}, {}, RigSide::none});
      pieces.back().parts.push_back(run.parts[i]);
    }
    return pieces;
  }

  void describe(Run& run) const {
    std::map<std::string, int> labels;
    int left = 0, right = 0;
    for (const auto& id : run.parts) {
      const auto& part = parts_.at(id);
      if (const auto label = label_of(part); !label.empty()) ++labels[label];
      if (run.qualifier.empty()) run.qualifier = part.meaning.qualifier;
      left += part.meaning.side == RigSide::left;
      right += part.meaning.side == RigSide::right;
    }
    const auto best = std::ranges::max_element(labels, {}, [](const auto& entry) { return entry.second; });
    if (best != labels.end()) run.label = best->first;
    if (left != right) run.side = left > right ? RigSide::left : RigSide::right;
    if (run.source != CharacterChainSource::ik_chain && !run.label.empty()) run.source = CharacterChainSource::names;
  }

  // A run that ends just above an IK chain of the same kind (a clavicle above the arm) joins it.
  void merge_into_ik_chains() {
    for (auto& ik : runs_) {
      if (ik.source != CharacterChainSource::ik_chain || ik.parts.empty()) continue;
      const auto parent = parts_[ik.parts.front()].parent;
      const auto above = std::ranges::find_if(runs_, [&](const Run& run) {
        return run.source != CharacterChainSource::ik_chain && !run.parts.empty() && parent && run.parts.back() == *parent;
      });
      if (above == runs_.end() || (!above->label.empty() && !ik.label.empty() && above->label != ik.label)) continue;
      // Only a run that leads into the chain alone, not a branch such as the chest.
      if (continuing(above->parts.back()).size() != 1) continue;
      if (above->parts.size() + ik.parts.size() > kMaximumCharacterChainParts) continue;
      if (parent == root_) continue;
      ik.parts.insert(ik.parts.begin(), above->parts.begin(), above->parts.end());
      if (ik.label.empty()) ik.label = above->label;
      if (ik.side == RigSide::none) ik.side = above->side;
      above->parts.clear();
    }
    std::erase_if(runs_, [](const Run& run) { return run.parts.empty(); });
  }

  bool from_root(const Run& run) const {
    const auto parent = parts_.at(run.parts.front()).parent;
    return parent ? parent == root_ : !root_;
  }

  bool reaches_ground(const Run& run) const {
    const auto tolerance = 0.12 * std::max(ground_ - top_, 1.0);
    return parts_.at(run.parts.back()).end.y >= ground_ - tolerance;
  }

  void label_by_placement() {
    for (auto& run : runs_) {
      if (!run.label.empty()) continue;
      if (run.source == CharacterChainSource::structure) run.source = CharacterChainSource::placement;
      if (reaches_ground(run)) run.label = "leg";
      else if (from_root(run) && continuing(run.parts.back()).size() >= 2) run.label = "spine";
      else if (from_root(run)) run.label = "tail";
      else run.label = placement_side(run) != RigSide::none ? "arm" : "head";
    }
  }

  // Sibling runs mirrored across their branch; the part on the screen's right is the
  // character's left, as for a character facing the viewer.
  RigSide placement_side(const Run& run) const {
    const auto parent = parts_.at(run.parts.front()).parent;
    for (const auto& other : runs_) {
      if (&other == &run || other.parts.size() != run.parts.size() || parts_.at(other.parts.front()).parent != parent)
        continue;
      const auto centre = parent ? parts_.at(*parent).pivot : Point{};
      const auto mine = parts_.at(run.parts.back()).end.x - centre.x;
      const auto theirs = parts_.at(other.parts.back()).end.x - centre.x;
      const auto noticeable = 0.02 * std::max(ground_ - top_, 1.0);
      if (mine * theirs < 0 && std::abs(mine) > noticeable && std::abs(theirs) > noticeable)
        return mine > 0 ? RigSide::left : RigSide::right;
    }
    return RigSide::none;
  }

  void assign_sides() {
    for (auto& run : runs_) {
      if (run.side != RigSide::none) continue;
      // Symmetry pairs: the partner run takes the other side.
      if (const auto partner = document_.rig_symmetry.partner_of(run.parts.front())) {
        const auto other = std::ranges::find_if(runs_, [&](const Run& r) { return r.parts.front() == *partner; });
        if (other != runs_.end()) {
          const bool right_of = parts_[run.parts.back()].end.x > parts_[other->parts.back()].end.x;
          const bool first = &run < &*other;
          run.side = right_of || (parts_[run.parts.back()].end.x == parts_[other->parts.back()].end.x && first)
                         ? RigSide::left : RigSide::right;
          if (other->side == RigSide::none) other->side = run.side == RigSide::left ? RigSide::right : RigSide::left;
          continue;
        }
      }
      run.side = placement_side(run);
    }
  }

  // Legs from two branches: those from the root are the hind pair.
  void qualify_legs() {
    bool at_root = false, elsewhere = false;
    for (const auto& run : runs_)
      if (run.label == "leg" && run.qualifier.empty()) (from_root(run) ? at_root : elsewhere) = true;
    if (!at_root || !elsewhere) return;
    for (auto& run : runs_)
      if (run.label == "leg" && run.qualifier.empty()) run.qualifier = from_root(run) ? "hind" : "front";
  }

  void name(CharacterSuggestion& result) const {
    std::map<std::string, int> used;
    for (const auto& run : runs_) {
      std::string base;
      if (run.side != RigSide::none) base = run.side == RigSide::left ? "Left " : "Right ";
      // A hind wheel or other non-leg chain is the rear one ("Left Rear Wheel").
      if (!run.qualifier.empty())
        base += (run.qualifier == "hind" && run.label != "leg" ? std::string("Rear") : title(run.qualifier)) + " ";
      base += run.label == "root" ? std::string("Body") : run.label.empty() ? std::string("Chain") : title(run.label);
      const auto count = ++used[base];
      auto chain_name = count == 1 ? base : base + " " + std::to_string(count);
      const bool contact = run.label == "leg" || run.label == "wheel";
      CharacterChain chain{make_uuid_v7(), std::move(chain_name), run.parts, contact};
      result.definition.chains.push_back(std::move(chain));
      result.sources.push_back(run.source);
    }
    if (root_) result.definition.root_part = *root_;
    // The size measure: a leg, the left and hind one first; else the rest height.
    std::optional<std::size_t> leg;
    for (std::size_t i = 0; i < runs_.size(); ++i) {
      if (runs_[i].label != "leg") continue;
      if (!leg) leg = i;
      if (runs_[i].side == RigSide::left && runs_[i].qualifier != "front") {
        leg = i;
        break;
      }
    }
    if (leg) {
      result.definition.size = CharacterSizeMeasure::chain;
      result.definition.size_chain = result.definition.chains[*leg].id;
    }
  }

  const Document& document_;
  Uuid owner_;
  const RigSynonyms& synonyms_;
  std::vector<Uuid> order_;
  std::unordered_map<Uuid, Part> parts_;
  bool bones_{};
  std::optional<Uuid> root_;
  std::unordered_set<Uuid> claimed_;
  std::vector<Run> ik_runs_, runs_;
  double top_{std::numeric_limits<double>::infinity()}, ground_{-std::numeric_limits<double>::infinity()};
};

}  // namespace

std::string_view character_chain_source_name(CharacterChainSource source) noexcept {
  switch (source) {
    case CharacterChainSource::ik_chain: return "ik_chain";
    case CharacterChainSource::names: return "names";
    case CharacterChainSource::structure: return "structure";
    case CharacterChainSource::placement: return "placement";
  }
  return "structure";
}

std::vector<Uuid> character_candidate_parts(const Document& document, const Uuid& owner) {
  const auto scope = character_parts_scope(document, owner);
  std::vector<Uuid> bones, groups;
  for (const auto& id : scope) {
    if (bone_of(document, id)) bones.push_back(id);
    else if (const auto* children = document.find_group(id) ? document.children_of(id) : nullptr; children && !children->empty())
      groups.push_back(id);
  }
  return bones.empty() ? groups : bones;
}

CharacterSuggestion suggest_character(const Document& document, const Uuid& owner, const RigSynonyms& synonyms) {
  if (!document.contains_node(owner)) return {};
  return Suggester(document, owner, synonyms).suggest();
}

}  // namespace vecto::core
