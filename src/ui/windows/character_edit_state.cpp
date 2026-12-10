#include "character_edit_state.hpp"

#include "vecto/core/document.hpp"
#include "vecto/core/drawing_layer_commands.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/rig_weight_overlay.hpp"
#include "vecto/core/session_commands.hpp"

#include <QtCore/QObject>
#include <QtCore/QPointer>

#include <algorithm>
#include <utility>
#include <vector>

namespace vecto::ui::windows {
namespace {

struct Listener final {
  QPointer<QObject> context;
  std::function<void()> changed;
};

std::vector<Listener>& listeners() {
  static std::vector<Listener> list;
  return list;
}

QString text_of(std::string_view text) { return QString::fromUtf8(text.data(), qsizetype(text.size())); }

QString name_of(const core::Document& document, const core::Uuid& id) {
  const auto name = document.name_of(id);
  return name.empty() ? QStringLiteral("Unnamed") : text_of(name);
}

}  // namespace

CharacterEditState& character_edit_state() {
  static CharacterEditState state;
  return state;
}

RetargetCanvasState& retarget_canvas_state() {
  static RetargetCanvasState state;
  return state;
}

void show_retarget_canvas(const core::Uuid& source, const core::Uuid& target) {
  auto& state = retarget_canvas_state();
  const bool shown = !source.empty() && !target.empty();
  const auto from = shown ? source : core::Uuid{};
  const auto to = shown ? target : core::Uuid{};
  if (state.source == from && state.target == to) return;
  state.source = from;
  state.target = to;
  state.hovered = {};
  state.armed = {};
  character_edit_changed();
}

void set_retarget_hovered(const core::Uuid& source_chain) {
  auto& state = retarget_canvas_state();
  if (state.hovered == source_chain) return;
  state.hovered = source_chain;
  character_edit_changed();
}

void set_retarget_armed(const core::Uuid& source_chain) {
  auto& state = retarget_canvas_state();
  if (state.armed == source_chain) return;
  state.armed = state.source.empty() ? core::Uuid{} : source_chain;
  if (!state.armed.empty()) character_edit_state().picking = false;
  character_edit_changed();
}

bool canvas_part_picking() { return character_edit_state().picking || !retarget_canvas_state().armed.empty(); }

const core::CharacterChain* character_chain_holding(const core::Document& document, const core::Uuid& owner,
                                                    const core::Uuid& part) {
  const auto* definition = document.characters.find(owner);
  if (!definition) return nullptr;
  const auto found = std::ranges::find_if(definition->chains, [&](const core::CharacterChain& chain) {
    return std::ranges::find(chain.parts, part) != chain.parts.end();
  });
  return found == definition->chains.end() ? nullptr : &*found;
}

QString retarget_pick_status(const core::Document& document) {
  const auto& state = retarget_canvas_state();
  auto chain_name = QStringLiteral("the row");
  if (const auto* source = document.characters.find(state.source))
    if (const auto chain = std::ranges::find(source->chains, state.armed, &core::CharacterChain::id);
        chain != source->chains.end())
      chain_name = text_of(chain->name);
  return QStringLiteral("Pick · click a part of %1 to pair %2 with its chain, or a part of %3 to pick another row · "
                        "Escape ends picking")
      .arg(name_of(document, state.target), chain_name, name_of(document, state.source));
}

QString pick_retarget_part(const core::Document& document, const std::vector<std::optional<core::Uuid>>& hits) {
  const auto& state = retarget_canvas_state();
  const auto part_of = [&](const core::Uuid& owner) -> std::optional<core::Uuid> {
    for (const auto& hit : hits)
      if (const auto part = character_part_for(document, owner, hit)) return part;
    return std::nullopt;
  };
  const auto name = [&](const core::Uuid& id) { return name_of(document, id); };
  const auto in_no_chain = [&](const core::Uuid& part, const core::Uuid& owner) {
    return QStringLiteral("%1 is in no chain of %2 · the map is unchanged").arg(name(part), name(owner));
  };
  if (const auto part = part_of(state.target)) {
    const auto* chain = character_chain_holding(document, state.target, *part);
    if (!chain) return in_no_chain(*part, state.target);
    if (!state.assign) return QStringLiteral("Open the Retarget window to pair chains");
    return state.assign(state.armed, chain->id);
  }
  if (const auto part = part_of(state.source)) {
    const auto* chain = character_chain_holding(document, state.source, *part);
    if (!chain) return in_no_chain(*part, state.source);
    set_retarget_armed(chain->id);
    return retarget_pick_status(document);
  }
  return QStringLiteral("Click a part of %1 or %2 · Escape ends picking").arg(name(state.target), name(state.source));
}

std::unordered_map<core::Uuid, core::CharacterSuggestion>& pending_character_suggestions() {
  static std::unordered_map<core::Uuid, core::CharacterSuggestion> pending;
  return pending;
}

const core::CharacterDefinition* shown_character_definition(const core::Document& document) {
  const auto& owner = character_edit_state().owner;
  if (owner.empty()) return nullptr;
  if (const auto found = pending_character_suggestions().find(owner); found != pending_character_suggestions().end())
    return &found->second.definition;
  return document.characters.find(owner);
}

void listen_character_edit(QObject* context, std::function<void()> changed) {
  listeners().push_back({context, std::move(changed)});
}

void character_edit_changed() {
  // The Character section's Pick and a Retarget row's Pick share the canvas: turning Pick on disarms the row.
  static bool was_picking = false;
  if (character_edit_state().picking && !was_picking) retarget_canvas_state().armed = {};
  was_picking = character_edit_state().picking;
  auto& list = listeners();
  std::erase_if(list, [](const Listener& listener) { return listener.context.isNull(); });
  // A listener may add another; call a copy.
  const auto calls = list;
  for (const auto& listener : calls)
    if (listener.context) listener.changed();
}

void set_character_picking(bool on) {
  auto& state = character_edit_state();
  if (state.picking == on) return;
  state.picking = on;
  character_edit_changed();
}

std::optional<core::Uuid> character_part_for(const core::Document& document, std::optional<core::Uuid> hit) {
  return character_part_for(document, character_edit_state().owner, hit);
}

std::optional<core::Uuid> character_part_for(const core::Document& document, const core::Uuid& owner,
                                             std::optional<core::Uuid> hit) {
  if (owner.empty()) return std::nullopt;
  const auto parts = core::character_candidate_parts(document, owner);
  for (auto node = hit; node; node = document.parent_of(*node)) {
    if (*node == owner) return std::nullopt;
    if (std::ranges::find(parts, *node) != parts.end()) return node;
  }
  return std::nullopt;
}

std::vector<core::Uuid> character_parts_between(const core::Document& document, const core::Uuid& from,
                                                const core::Uuid& to) {
  const auto candidates = core::character_candidate_parts(document, character_edit_state().owner);
  const auto candidate = [&](const core::Uuid& id) { return std::ranges::find(candidates, id) != candidates.end(); };
  std::vector<core::Uuid> path;
  for (std::optional<core::Uuid> at = to; at; at = document.parent_of(*at)) {
    if (*at == from) {
      path.push_back(from);
      std::ranges::reverse(path);
      return path;
    }
    if (candidate(*at)) path.push_back(*at);
  }
  return {};
}

std::vector<core::Uuid> character_chain_through(const core::Document& document, std::vector<core::Uuid> parts) {
  const auto scope = core::character_parts_scope(document, character_edit_state().owner);
  const auto position = [&](const core::Uuid& id) { return std::ranges::find(scope, id) - scope.begin(); };
  std::ranges::sort(parts, {}, position);
  std::vector<core::Uuid> chain;
  for (const auto& part : parts) {
    if (chain.empty()) {
      chain.push_back(part);
      continue;
    }
    // A part that is not below the previous one stays as it is; validation names the problem.
    auto between = character_parts_between(document, chain.back(), part);
    if (between.empty()) chain.push_back(part);
    else chain.insert(chain.end(), between.begin() + 1, between.end());
  }
  return chain;
}

QString pick_character_part(core::EditorServices& editor, const core::Uuid& part) {
  const auto& state = character_edit_state();
  const auto& document = editor.session.document();
  if (pending_character_suggestions().contains(state.owner))
    return QStringLiteral("Accept or Discard the suggestion before picking parts");
  const auto* current = document.characters.find(state.owner);
  if (!current) return QStringLiteral("The character has no definition");
  auto definition = *current;
  const auto active = std::ranges::find_if(definition.chains, [&](const core::CharacterChain& chain) {
    return chain.id == state.active_chain;
  });
  if (active == definition.chains.end()) return QStringLiteral("Choose a chain to pick parts for");
  const auto name = [&](const core::Uuid& id) { return text_of(document.name_of(id)); };
  const auto chain_name = text_of(active->name);
  auto& parts = active->parts;
  const bool removing = std::ranges::find(parts, part) != parts.end();
  std::vector<core::Uuid> added;
  if (removing) {
    std::erase(parts, part);
  } else if (parts.empty()) {
    added = {part};
    parts = added;
  } else if (auto below = character_parts_between(document, parts.back(), part); !below.empty()) {
    added.assign(below.begin() + 1, below.end());
    parts.insert(parts.end(), added.begin(), added.end());
  } else if (auto above = character_parts_between(document, part, parts.front()); !above.empty()) {
    added.assign(above.begin(), above.end() - 1);
    parts.insert(parts.begin(), added.begin(), added.end());
  } else {
    return QStringLiteral("%1 is not above or below %2. Take parts out with x to start the chain elsewhere")
        .arg(name(part), chain_name);
  }
  for (auto& chain : definition.chains)
    if (chain.id != state.active_chain)
      std::erase_if(chain.parts, [&](const core::Uuid& id) { return std::ranges::find(added, id) != added.end(); });
  const auto result_parts = parts;
  const auto result = editor.drawing_layers.set_character_definition(std::move(definition),
                                                                     removing ? "Remove Chain Part" : "Add Chain Part");
  if (!result.ok) return text_of(result.message);
  if (result_parts.empty()) return QStringLiteral("%1 has no parts · click its first bone · Escape ends picking").arg(chain_name);
  if (result_parts.size() == 1)
    return QStringLiteral("%1 starts at %2 · now click its last bone · Escape ends picking")
        .arg(chain_name, name(result_parts.front()));
  return QStringLiteral("%1 · %2 to %3, %4 parts · click below or above to extend, or a part to take it out · "
                        "Escape ends picking")
      .arg(chain_name, name(result_parts.front()), name(result_parts.back()))
      .arg(result_parts.size());
}

std::uint32_t character_chain_color(std::size_t index) { return core::rig_weight_bone_color(index); }

}  // namespace vecto::ui::windows
