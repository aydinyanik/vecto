#include "vecto/core/modifier_input.hpp"

#include "vecto/core/object_output.hpp"

#include <algorithm>
#include <unordered_set>

namespace vecto::core {
namespace {

std::string_view trimmed(std::string_view text) noexcept {
  const auto space = [](char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; };
  while (!text.empty() && space(text.front())) text.remove_prefix(1);
  while (!text.empty() && space(text.back())) text.remove_suffix(1);
  return text;
}
char folded(char c) noexcept { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; }
// Length of the UTF-8 sequence starting at `text[index]`.
std::size_t sequence_length(std::string_view text, std::size_t index) noexcept {
  std::size_t length = 1;
  while (index + length < text.size() && (static_cast<unsigned char>(text[index + length]) & 0xC0) == 0x80) ++length;
  return length;
}

}  // namespace

bool name_pattern_matches(std::string_view pattern, std::string_view name) noexcept {
  pattern = trimmed(pattern);
  name = trimmed(name);
  // Iterative wildcard match: backtrack to the last * on a mismatch.
  std::size_t p = 0, n = 0, star = std::string_view::npos, resume = 0;
  while (n < name.size()) {
    if (p < pattern.size() && pattern[p] == '*') {
      star = p++;
      resume = n;
    } else if (p < pattern.size() && pattern[p] == '?') {
      ++p;
      n += sequence_length(name, n);
    } else if (p < pattern.size() && folded(pattern[p]) == folded(name[n])) {
      ++p;
      ++n;
    } else if (star != std::string_view::npos) {
      p = star + 1;
      resume += sequence_length(name, resume);
      n = resume;
    } else {
      return false;
    }
  }
  while (p < pattern.size() && pattern[p] == '*') ++p;
  return p == pattern.size();
}

bool valid_modifier_input(const ModifierInput& input) noexcept {
  if (input.rows.size() > kMaxInputRows || static_cast<std::size_t>(input.unselected) >= kInputUnselectedNames.size() ||
      static_cast<std::size_t>(input.contour_match) >= kInputContourMatchNames.size()) return false;
  std::unordered_set<std::string> ids;
  for (const auto& row : input.rows)
    if (!is_uuid_v7(row.id.text()) || !ids.insert(row.id.text()).second ||
        static_cast<std::size_t>(row.operation) >= kInputOperationNames.size() ||
        row.set_pattern.size() > kMaxInputPatternLength || row.object_pattern.size() > kMaxInputPatternLength)
      return false;
  return true;
}

std::vector<std::string> input_row_properties(const InputRow& row) {
  return {input_row_property(row.id, "enabled"), input_row_property(row.id, "operation"),
          input_row_property(row.id, "invert")};
}

std::string selection_set_display_name(const Document& document, const SelectionSetRef& ref) {
  if (ref.key.starts_with("characters/")) {
    if (const auto* text = document.find_text(ref.owner))
      for (const auto& set : text->character_selections)
        if (ref.key == "characters/" + set.id) return set.name;
    return {};
  }
  if (ref.key.starts_with("points/")) {
    if (const auto* path = document.find_path(ref.owner))
      for (const auto& tag : path->point_selection_tags)
        if (ref.key == "points/" + tag.id.text()) return tag.name;
    return {};
  }
  if (ref.key.starts_with("generated/")) {
    for (const auto& output : object_selection_outputs(document, ref.owner))
      if (output.key == ref.key) return std::string(output.name);
    return {};
  }
  const auto* generate = document.find_generate_modifier(ref.owner);
  const auto* points = document.find_point_generator(ref.owner);
  const auto* resources = generate ? &generate->cloner_components : points ? &points->cloner_components : nullptr;
  if (resources)
    for (const auto& resource : *resources)
      if (resource.kind == ComponentResourceKind::selection_set &&
          resource.domain != ComponentDomain::curve_segment && ref.key == "members/" + resource.id.text())
        return resource.name;
  return {};
}

std::vector<SelectionSetRef> object_selection_sets(const Document& document, const Uuid& owner) {
  std::vector<SelectionSetRef> result;
  if (const auto* path = document.find_path(owner))
    for (const auto& tag : path->point_selection_tags) result.push_back({owner, "points/" + tag.id.text()});
  if (const auto* text = document.find_text(owner))
    for (const auto& set : text->character_selections) result.push_back({owner, "characters/" + set.id});
  for (const auto& output : object_selection_outputs(document, owner))
    if (object_selection_enabled(document, owner, output.key)) result.push_back({owner, std::string(output.key)});
  const auto* generate = document.find_generate_modifier(owner);
  const auto* points = document.find_point_generator(owner);
  const auto* resources = generate ? &generate->cloner_components : points ? &points->cloner_components : nullptr;
  if (resources)
    for (const auto& resource : *resources)
      if (resource.kind == ComponentResourceKind::selection_set && resource.domain != ComponentDomain::curve_segment)
        result.push_back({owner, "members/" + resource.id.text()});
  return result;
}

namespace {
// Every node under the artboards, depth first in paint order.
template <class Visit>
void visit_nodes(const Document& document, std::vector<Uuid> pending, Visit&& visit) {
  std::ranges::reverse(pending);
  while (!pending.empty()) {
    const auto id = pending.back();
    pending.pop_back();
    visit(id);
    if (const auto* children = document.children_of(id))
      for (auto child = children->rbegin(); child != children->rend(); ++child) pending.push_back(*child);
  }
}
std::vector<Uuid> artboard_roots(const Document& document) {
  std::vector<Uuid> roots;
  for (const auto& artboard : document.artboards()) roots.insert(roots.end(), artboard.children.begin(), artboard.children.end());
  return roots;
}
}  // namespace

std::vector<Uuid> document_nodes(const Document& document) {
  std::vector<Uuid> result;
  visit_nodes(document, artboard_roots(document), [&](const Uuid& id) { result.push_back(id); });
  return result;
}

std::vector<SelectionSetRef> document_selection_sets(const Document& document) {
  std::vector<SelectionSetRef> result;
  visit_nodes(document, artboard_roots(document), [&](const Uuid& id) {
    auto sets = object_selection_sets(document, id);
    result.insert(result.end(), std::make_move_iterator(sets.begin()), std::make_move_iterator(sets.end()));
  });
  return result;
}

std::vector<SelectionSetRef> input_matched_sets(const Document& document, const ModifierInput& input,
                                                std::span<const SelectionSetRef> sets) {
  std::vector<SelectionSetRef> result;
  for (const auto& ref : sets) {
    const auto name = selection_set_display_name(document, ref);
    const auto owner = document.name_of(ref.owner);
    if (std::ranges::any_of(input.rows, [&](const InputRow& row) {
          return row.enabled && name_pattern_matches(row.set_pattern, name) &&
              (trimmed(row.object_pattern).empty() || name_pattern_matches(row.object_pattern, owner));
        })) result.push_back(ref);
  }
  return result;
}

std::size_t selection_name_signature(const Document& document, const Uuid& node) {
  std::string names(document.name_of(node));
  for (const auto& ref : object_selection_sets(document, node)) names += '\n' + selection_set_display_name(document, ref);
  return std::hash<std::string>{}(names);
}

std::vector<InputSetName> input_set_catalog(const Document& document, const Uuid& modifier, bool unpublished) {
  // A modifier with geometry children reads them; one holding only Fields and
  // Effectors reads its siblings (hierarchy_evaluator.cpp, without_inputs). A
  // Selection Set Field reads the whole document.
  const auto configures = [&](const Uuid& id) { return document.find_field(id) || document.find_effector(id); };
  std::vector<Uuid> roots;
  if (document.find_field(modifier)) roots = artboard_roots(document);
  else if (const auto* children = document.children_of(modifier))
    for (const auto& child : *children)
      if (!configures(child)) roots.push_back(child);
  if (roots.empty() && !document.find_field(modifier)) {
    const std::vector<Uuid>* siblings = nullptr;
    if (const auto parent = document.parent_of(modifier)) siblings = document.children_of(*parent);
    else if (const auto* artboard = document.owning_artboard(modifier)) siblings = &artboard->children;
    if (siblings)
      for (const auto& sibling : *siblings)
        if (sibling != modifier && !configures(sibling)) roots.push_back(sibling);
  }
  std::vector<InputSetName> result;
  std::vector<std::unordered_set<std::string>> owners;
  const auto same_name = [](std::string_view a, std::string_view b) {
    a = trimmed(a);
    b = trimmed(b);
    return std::ranges::equal(a, b, [](char x, char y) { return folded(x) == folded(y); });
  };
  const auto add = [&](const SelectionSetRef& ref, bool published) {
    auto name = selection_set_display_name(document, ref);
    if (trimmed(name).empty()) return;
    const auto found = std::ranges::find_if(result, [&](const InputSetName& entry) {
      return same_name(entry.name, name);
    });
    const auto index = static_cast<std::size_t>(found - result.begin());
    if (found == result.end()) {
      result.push_back({std::move(name), {}, {}, false});
      owners.emplace_back();
    }
    auto& entry = result[index];
    entry.published = entry.published || published;
    if (!published) entry.unpublished.push_back(ref);
    if (owners[index].insert(ref.owner.text()).second) entry.owners.emplace_back(document.name_of(ref.owner));
  };
  visit_nodes(document, std::move(roots), [&](const Uuid& id) {
    for (const auto& ref : object_selection_sets(document, id)) add(ref, true);
    if (unpublished)
      for (const auto& output : object_selection_outputs(document, id))
        if (!object_selection_enabled(document, id, output.key)) add({id, std::string(output.key)}, false);
  });
  return result;
}

bool input_row_matches(const InputRow& row, const std::vector<InputSetName>& catalog) {
  const bool any_object = trimmed(row.object_pattern).empty();
  return std::ranges::any_of(catalog, [&](const InputSetName& entry) {
    return name_pattern_matches(row.set_pattern, entry.name) &&
        (any_object || std::ranges::any_of(entry.owners, [&](const std::string& owner) {
          return name_pattern_matches(row.object_pattern, owner);
        }));
  });
}

bool publish_named_outputs(Document& document, const Uuid& modifier, const ModifierInput* before,
                           const ModifierInput& after) {
  if (!modifier_input_restricts(document, modifier)) return true;
  std::vector<InputSetName> catalog;
  bool listed = false;
  for (const auto& row : after.rows) {
    const auto pattern = trimmed(row.set_pattern);
    if (!row.enabled || pattern.empty() || pattern.find_first_of("*?") != std::string_view::npos) continue;
    // Only rows that are new or name something new switch outputs on.
    const InputRow* old = nullptr;
    if (before)
      if (const auto found = std::ranges::find(before->rows, row.id, &InputRow::id); found != before->rows.end())
        old = &*found;
    if (old && old->set_pattern == row.set_pattern && old->object_pattern == row.object_pattern) continue;
    if (!listed) { catalog = input_set_catalog(document, modifier, true); listed = true; }
    for (const auto& entry : catalog) {
      if (!name_pattern_matches(row.set_pattern, entry.name)) continue;
      for (const auto& ref : entry.unpublished) {
        if (!trimmed(row.object_pattern).empty() && !name_pattern_matches(row.object_pattern, document.name_of(ref.owner)))
          continue;
        const auto* object = document.object_of(ref.owner);
        if (!object) continue;
        auto outputs = object->selection_outputs;
        auto* value = generated_selection_value(outputs, ref.key);
        if (!value) continue;
        *value = true;
        if (!document.set_object_output(ref.owner, outputs, object->geometry_output)) return false;
      }
    }
  }
  return true;
}

}  // namespace vecto::core
