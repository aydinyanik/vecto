#include "vecto/core/editor_core.hpp"
#include "vecto/core/field_commands.hpp"
#include "vecto/core/modifier_input.hpp"
#include "vecto/core/session_commands.hpp"

#include <algorithm>
#include <utility>

namespace vecto::core {
namespace {

ActionResult failure(std::string message) { return {false, std::move(message)}; }

// One animated member of an Input: its address, and its value in the requested,
// stored and displayed Inputs (nullptr where the row does not exist there).
template <class T>
struct Member final {
  std::string property;
  T* requested;
  const T* base;
  const T* shown;
};

// Keeps the base where the value did not change or a key takes the change, and
// queues the key. Fails when animation of the member is locked.
template <class T, class Encode>
bool stage(const Document& candidate, const Uuid& owner, Member<T> member, bool auto_key,
           std::vector<AnimationSample>& keys, Encode encode) {
  if (!member.base || !member.shown) return true;  // A new row: its values are the base.
  const T requested = *member.requested;
  const bool changed = requested != *member.shown;
  const auto* track = candidate.find_container_animation_track(owner, member.property);
  const bool key = changed && (track ? track->enabled : auto_key);
  if (changed && !animation_component_editable(candidate, {owner, member.property})) return false;
  if (!changed || key) *member.requested = *member.base;
  if (key) keys.push_back({{}, owner, member.property, encode(requested)});
  return true;
}

const InputRow* row_of(const ModifierInput* input, const Uuid& id) {
  if (!input) return nullptr;
  const auto found = std::ranges::find(input->rows, id, &InputRow::id);
  return found == input->rows.end() ? nullptr : &*found;
}

}  // namespace

ActionResult FieldCommands::set_modifier_inputs(std::vector<std::pair<Uuid, ModifierInput>> inputs) {
  if (!editor_.session_.document_open) return failure("cannot edit Input in a closed document");
  const auto& source = editor_.session_.document;
  const auto& displayed = editor_.session.evaluated_document();
  Document candidate = source;
  std::vector<AnimationSample> keys;
  const bool auto_key = editor_.timeline_.auto_key;
  for (auto& [owner, input] : inputs) {
    const auto* stored = modifier_input(source, owner);
    if (!stored) return failure("only modifiers and Selection Set Fields have an Input");
    if (source.effective_lock(owner, LockScope::full_branch) || source.effective_lock(owner, LockScope::hierarchy))
      return failure("Input owner belongs to a locked branch");
    if (!valid_modifier_input(input)) return failure("Input rows are invalid");
    const auto* shown = modifier_input(displayed, owner);
    // Rows that no longer exist lose their tracks.
    std::vector<Uuid> removed;
    for (const auto& track : candidate.container_animation_tracks())
      if (track.owner == owner && track.property.starts_with(kInputRowPrefix) &&
          std::ranges::none_of(input.rows, [&](const InputRow& row) {
            return track.property.starts_with(input_row_property(row.id, ""));
          })) removed.push_back(track.id);
    for (const auto& id : removed)
      if (!candidate.delete_animation_track(id)) return failure("Input animation could not be removed");
    const auto text = [](auto name) { return [name](auto value) { return AnimationValue{std::string(name(value))}; }; };
    const auto flag = [](bool value) { return AnimationValue{value}; };
    bool staged = true;
    if (modifier_input_restricts(source, owner))
      staged = stage(candidate, owner, Member<InputUnselected>{std::string(kInputUnselected), &input.unselected,
          &stored->unselected, shown ? &shown->unselected : nullptr}, auto_key, keys, text(input_unselected_name));
    else input.unselected = stored->unselected;
    if (modifier_input_per_contour(source, owner))
      staged = staged && stage(candidate, owner, Member<InputContourMatch>{std::string(kInputContourMatch),
          &input.contour_match, &stored->contour_match, shown ? &shown->contour_match : nullptr}, auto_key, keys,
          text(input_contour_match_name));
    for (auto& row : input.rows) {
      const auto* base = row_of(stored, row.id);
      const auto* sampled = row_of(shown, row.id);
      staged = staged &&
          stage(candidate, owner, Member<bool>{input_row_property(row.id, "enabled"), &row.enabled,
              base ? &base->enabled : nullptr, sampled ? &sampled->enabled : nullptr}, auto_key, keys, flag) &&
          stage(candidate, owner, Member<InputOperation>{input_row_property(row.id, "operation"), &row.operation,
              base ? &base->operation : nullptr, sampled ? &sampled->operation : nullptr}, auto_key, keys,
              text(input_operation_name)) &&
          stage(candidate, owner, Member<bool>{input_row_property(row.id, "invert"), &row.invert,
              base ? &base->invert : nullptr, sampled ? &sampled->invert : nullptr}, auto_key, keys, flag);
    }
    if (!staged) return failure("Input animation is locked");
    if (!publish_named_outputs(candidate, owner, stored, input)) return failure("a named output could not be switched on");
    bool replaced = false;
    if (const auto* bend = candidate.find_bend(owner)) {
      auto replacement = *bend;
      replacement.input = std::move(input);
      replaced = replacement == *bend || candidate.replace_bend(owner, std::move(replacement));
    } else if (const auto* generate = candidate.find_generate_modifier(owner)) {
      auto replacement = *generate;
      replacement.input = std::move(input);
      replaced = replacement == *generate || candidate.replace_generate_modifier(owner, std::move(replacement));
    } else if (const auto* field = candidate.find_field(owner)) {
      auto replacement = *field;
      replacement.input = std::move(input);
      replaced = replacement == *field || candidate.replace_field(owner, std::move(replacement));
    }
    if (!replaced) return failure("Input edit failed atomically");
  }
  for (const auto& key : keys)
    if (!candidate.upsert_animation_key(key.owner, key.property, editor_.timeline_.current_frame, key.value,
                                        AnimationInterpolation::step))
      return failure("Input key could not be set");
  if (candidate == source) return {true, {}};
  const auto before = editor_.session_.transaction ? std::optional<Snapshot>{} : std::optional<Snapshot>{editor_.snapshot()};
  editor_.session_.document = std::move(candidate);
  editor_.evaluate();
  if (before) editor_.push_history("Edit Input", *before);
  return {true, {}};
}

}  // namespace vecto::core
