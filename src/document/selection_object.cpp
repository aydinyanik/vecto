#include "vecto/core/selection_object.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/group_intent.hpp"
#include "vecto/core/document_intents.hpp"
#include "vecto/core/modifier_input.hpp"
#include <algorithm>
#include <unordered_set>

namespace vecto::core {
namespace {
std::string_view trim(std::string_view s) {
  while (!s.empty() && (s.front() == ' ' || s.front() == '\t' || s.front() == '\r')) s.remove_prefix(1);
  while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r')) s.remove_suffix(1);
  return s;
}
std::vector<std::string_view> split(std::string_view s, bool rules) {
  std::vector<std::string_view> out;
  while (!s.empty()) {
    const auto at = rules ? s.find_first_of(";\n") : s.find('/');
    const auto part = trim(s.substr(0, at));
    if (!part.empty() || !rules) out.push_back(part);
    if (at == s.npos) break;
    s.remove_prefix(at + 1);
  }
  return out;
}
bool matches(std::string_view rule, const std::vector<std::string_view>& path) {
  const auto parts = split(rule, false);
  // Dynamic programming bounds recursive ** matching without exponential backtracking.
  std::vector<bool> previous(path.size() + 1), next(path.size() + 1);
  previous[0] = true;
  for (std::size_t segment = 0; segment < parts.size(); ++segment) {
    const auto part = parts[segment];
    std::fill(next.begin(), next.end(), false);
    if (part == "**") {
      const bool trailing = segment + 1 == parts.size();
      next[0] = !trailing && previous[0];
      for (std::size_t n = 1; n <= path.size(); ++n) next[n] = previous[trailing ? n - 1 : n] || next[n - 1];
    } else {
      for (std::size_t n = 1; n <= path.size(); ++n)
        next[n] = previous[n - 1] && name_pattern_matches(part, path[n - 1]);
    }
    previous.swap(next);
  }
  return previous.back();
}
bool ancestor(const Document& doc, const Uuid& parent, const Uuid& child) {
  for (auto at = std::optional{child}; at; at = doc.parent_of(*at)) if (*at == parent) return true;
  return false;
}
}
const SelectionObjectIntent* selection_object(const Document& doc, const Uuid& id) {
  const auto* group = doc.find_group(id);
  return group && group->selection_object ? &*group->selection_object : nullptr;
}
bool valid_selection_rules(std::string_view text, std::string* error) {
  const auto fail = [&](const char* message) { if (error) *error = message; return false; };
  if (text.size() > 16384) return fail("Selection rules exceed 16384 characters");
  const auto rules = split(text, true);
  if (rules.size() > 128) return fail("Selection supports at most 128 rules per field");
  for (auto rule : rules) {
    if (rule.find('\\') != rule.npos) return fail("Use / between hierarchy levels");
    if (rule.front() == '/' || rule.back() == '/' || rule.find("//") != rule.npos)
      return fail("Use nonempty path segments separated by a single forward slash (/)");
    for (auto part : split(rule, false))
      if (part.empty() || (part.find("**") != part.npos && part != "**"))
        return fail("Recursive ** must occupy an entire path segment");
  }
  return true;
}
bool valid_selection_group(const GroupIntent& g) {
  return !g.selection_object || (valid_selection_rules(g.selection_object->include) &&
      valid_selection_rules(g.selection_object->exclude) && !g.dimension && !g.layout && !g.filter_layer &&
      !g.recording && !g.perspective && !g.pattern && !g.live_paint && !g.editorial && !g.composition &&
      !g.camera && !g.alembic && !g.alembic_proxy && !g.drawing_sheet && !g.bone);
}
std::string selection_object_path(const Document& doc, const Uuid& id) {
  std::vector<std::string_view> names;
  for (auto at = std::optional{id}; at; at = doc.parent_of(*at)) names.push_back(doc.name_of(*at));
  std::string result;
  for (auto it = names.rbegin(); it != names.rend(); ++it) {
    if (!result.empty()) result += '/';
    result += *it;
  }
  return result;
}
SelectionObjectResult resolve_selection_object(const Document& doc, const Uuid& id) {
  SelectionObjectResult result;
  const auto* intent = selection_object(doc, id);
  if (!intent || !doc.enabled_of(id).value_or(false)) return result;
  const auto includes = split(intent->include, true), excludes = split(intent->exclude, true);
  if (includes.empty()) return result;
  for (const auto& node : document_nodes(doc)) {
    if (selection_object(doc, node)) continue; // collections do not recursively include collections
    const auto text = selection_object_path(doc, node);
    const auto path = split(text, false);
    if (std::ranges::any_of(includes, [&](auto rule) { return matches(rule, path); }) &&
        !std::ranges::any_of(excludes, [&](auto rule) { return matches(rule, path); })) result.members.push_back(node);
  }
  result.roots = doc.hierarchy_roots(result.members);
  return result;
}
bool selection_object_member(const Document& doc, const Uuid& node) {
  if (selection_object(doc, node)) return false;
  const auto text = selection_object_path(doc, node);
  const auto path = split(text, false);
  return std::ranges::any_of(doc.groups(), [&](const GroupIntent& group) {
    if (!group.selection_object || !doc.enabled_of(group.id).value_or(false)) return false;
    const auto includes = split(group.selection_object->include, true), excludes = split(group.selection_object->exclude, true);
    return std::ranges::any_of(includes, [&](auto rule) { return matches(rule, path); }) &&
        !std::ranges::any_of(excludes, [&](auto rule) { return matches(rule, path); });
  });
}
AffineTransform selection_source_parent(const Document& doc, const Uuid& owner, const Uuid& source, AffineTransform parent) {
  const auto world = doc.world_matrix(owner);
  const auto inverse_owner = world ? inverse(*world) : std::nullopt;
  const auto source_parent = doc.parent_of(source);
  const auto source_world = source_parent ? doc.world_matrix(*source_parent) : std::optional{AffineTransform{}};
  return inverse_owner && source_world ? compose(parent, compose(*inverse_owner, *source_world)) : parent;
}
namespace {
bool references_owner(const Document& doc, const Uuid& source, const Uuid& owner) {
  std::vector<Uuid> pending{source};
  std::unordered_set<Uuid> visited;
  while (!pending.empty()) {
    const auto id = pending.back(); pending.pop_back();
    if (id == owner) return true;
    if (!visited.insert(id).second) continue;
    if (selection_object(doc, id)) {
      const auto resolved = resolve_selection_object(doc, id);
      pending.insert(pending.end(), resolved.roots.begin(), resolved.roots.end());
    } else {
      if (const auto* children = doc.children_of(id)) pending.insert(pending.end(), children->begin(), children->end());
      if (const auto* instance = doc.find_instance(id)) pending.push_back(instance->source);
    }
  }
  return false;
}
}
bool configures_modifier(const Document& doc, const Uuid& id) {
  return doc.find_field(id) || doc.find_effector(id);
}
std::vector<Uuid> selection_generator_sources(const Document& doc, const Uuid& owner) {
  std::vector<Uuid> result;
  const auto* children = doc.children_of(owner);
  if (!children) return result;
  std::unordered_set<Uuid> seen;
  for (const auto& child : *children) {
    const auto append = [&](const Uuid& source) {
      if (!ancestor(doc, source, owner) && seen.insert(source).second) result.push_back(source);
    };
    if (selection_object(doc, child)) {
      for (const auto& source : resolve_selection_object(doc, child).roots)
        if (!references_owner(doc, source, owner)) append(source);
    } else append(child);
  }
  const std::unordered_set<Uuid> selected(result.begin(), result.end());
  std::erase_if(result, [&](const Uuid& id) {
    for (auto at = doc.parent_of(id); at; at = doc.parent_of(*at)) if (selected.contains(*at)) return true;
    return false;
  });
  return result;
}

std::vector<Uuid> expand_selection_references(const Document& doc, const std::vector<Uuid>& references) {
  std::vector<Uuid> result;
  std::unordered_set<Uuid> seen;
  const auto append = [&](const Uuid& id) {
    if (seen.insert(id).second) result.push_back(id);
  };
  for (const auto& reference : references) {
    if (!selection_object(doc, reference)) {
      append(reference);
      continue;
    }
    for (const auto& member : resolve_selection_object(doc, reference).roots) append(member);
  }
  return result;
}
}
