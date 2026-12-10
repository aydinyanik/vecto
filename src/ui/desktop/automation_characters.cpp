#include "automation_characters.hpp"
#include "automation_export.hpp"
#include "automation_game_skins.hpp"  // GAME-032

#include "automation_protocol.hpp"
#include "../windows/rig_synonym_settings.hpp"
#include "vecto/core/automation_characters.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"

#include <QtCore/QJsonArray>

#include <algorithm>
#include <array>
#include <cmath>

// Retargeting R1 (docs/plans/animation-layers-and-clips.md section 10.1): Character Definitions as JSON, read and
// written through the same DrawingLayerCommands as Attributes › Character › Character.
namespace vecto_desktop::automation {
using namespace vecto::core;
namespace {
// CharacterEditKind order.
constexpr std::array kKinds{"define",        "set",           "remove",          "capture_pose", "apply_pose",
                             "clear_pose",    "save_template", "rename_template", "remove_template",
                             "add_template"};

bool present(const QJsonObject& o, const QString& key) { return o.contains(key) && !o.value(key).isNull(); }

QJsonArray items(const QJsonObject& o, const QString& key, qsizetype limit) {
  if (!o.value(key).isArray()) throw Error("invalid_request", "Expected an array");
  const auto values = o.value(key).toArray();
  if (values.size() > limit) throw Error("limit_exceeded", "Too many entries");
  return values;
}

QString id_text(const QJsonValue& value) {
  if (!value.isString() || value.toString().isEmpty() || value.toString().size() > 128)
    throw Error("invalid_request", "Every ID must be a bounded nonempty string");
  return value.toString();
}

Uuid uuid(const QJsonValue& value) {
  const auto text = id_text(value).toStdString();
  if (!is_uuid_v7(text)) throw Error("invalid_request", "IDs are UUIDs");
  return Uuid{text};
}

std::string name(const QJsonObject& o) {
  const auto text = string(o, "name", static_cast<int>(kMaximumCharacterNameBytes)).trimmed();
  if (text.isEmpty()) throw Error("invalid_request", "Names are nonempty");
  return text.toStdString();
}

QJsonObject refused(QJsonObject result, const LifecycleRefusal& refusal, const std::vector<PropertyTargetRefusal>& targets) {
  result["error"] = QJsonObject{{"code", text(refusal.code)}, {"message", text(refusal.message)}};
  QJsonArray list;
  for (const auto& item : targets) {
    if (list.size() == 48) break;
    list.append(QJsonObject{{"target", text(item.target)}, {"code", text(item.code)}});
  }
  result["refused"] = list;
  return result;
}

QJsonValue optional_id(const Uuid& id) { return id.empty() ? QJsonValue() : QJsonValue(text(id.text())); }

QJsonObject encode(const CharacterView& view) {
  const auto& definition = view.definition;
  QJsonArray chains;
  for (std::size_t i = 0; i < definition.chains.size(); ++i) {
    const auto& chain = definition.chains[i];
    QJsonArray parts;
    for (const auto& part : chain.parts) parts.append(text(part.text()));
    QJsonObject entry{{"id", text(chain.id.text())}, {"name", text(chain.name)}, {"parts", parts},
                      {"contact", chain.contact}};
    if (i < view.chain_lengths.size()) entry["length"] = view.chain_lengths[i];
    if (i < view.sources.size()) entry["source"] = text(character_chain_source_name(view.sources[i]));
    chains.append(entry);
  }
  QJsonArray pose;
  for (const auto& value : definition.retarget_pose)
    pose.append(QJsonObject{{"part", text(value.part.text())}, {"property", text(value.property)}, {"value", value.value}});
  // GAME-045: the character's Game Export settings (edited with kind "game_character").
  const auto& game = definition.game_export;
  // GAME-044: Sizes as the list of checked multipliers (0.5, 1, 2).
  QJsonArray sizes;
  for (const auto bit : {kGameCharacterSizeHalf, kGameCharacterSizeOne, kGameCharacterSizeDouble})
    if ((game.sizes & bit) != 0) sizes.append(game_character_size_factor(bit));
  const QJsonObject game_export{{"output_name", text(game.output_name)},
                                {"atlas_scale", game.atlas_scale},
                                {"padding", static_cast<double>(game.padding)},
                                {"deformation", text(game_character_deformation_name(game.deformation))},
                                {"tolerance", game.tolerance},
                                {"sizes", sizes},  // GAME-044
                                {"page_size", static_cast<double>(game.page_size)},
                                {"alpha", text(game_character_alpha_name(game.alpha))},
                                {"shared_atlas", text(game.shared_atlas)},
                                {"skins", game_character_skins_json(nullptr, game)},  // GAME-032
                                {"active_skin", game_character_active_skin_json(game)}};
  return {{"root", text(definition.owner.text())},
          {"game_export", game_export},
          {"root_part", optional_id(definition.root_part)},
          {"size", QJsonObject{{"measure", text(character_size_measure_name(definition.size))},
                               {"chain", definition.size == CharacterSizeMeasure::chain ? optional_id(definition.size_chain)
                                                                                        : QJsonValue()},
                               {"value", view.size}}},
          {"chains", chains},
          {"retarget_pose", pose},
          {"problem", view.problem.empty() ? QJsonValue() : QJsonValue(text(view.problem))}};
}

// A whole definition: chains without an ID get new ones; the size chain is named by ID or chain name.
CharacterDefinition decode(const QJsonObject& o) {
  CharacterDefinition definition;
  if (present(o, "root_part")) definition.root_part = uuid(o.value("root_part"));
  for (const auto& item : items(o, "chains", static_cast<qsizetype>(kMaximumCharacterChains))) {
    if (!item.isObject()) throw Error("invalid_request", "A chain is {id?, name, parts, contact?}");
    const auto entry = item.toObject();
    CharacterChain chain{present(entry, "id") ? uuid(entry.value("id")) : make_uuid_v7(), name(entry), {}, false};
    for (const auto& part : items(entry, "parts", static_cast<qsizetype>(kMaximumCharacterChainParts)))
      chain.parts.push_back(uuid(part));
    if (present(entry, "contact")) {
      if (!entry.value("contact").isBool()) throw Error("invalid_request", "contact is a Boolean");
      chain.contact = entry.value("contact").toBool();
    }
    definition.chains.push_back(std::move(chain));
  }
  if (present(o, "size")) {
    const auto size = object(o, "size");
    const auto measure = parse_character_size_measure(string(size, "measure", 16).toStdString());
    if (!measure) throw Error("invalid_request", "The size measure is rest_height or chain");
    definition.size = *measure;
    if (*measure == CharacterSizeMeasure::chain) {
      const auto chain = id_text(size.value("chain")).toStdString();
      const auto found = std::ranges::find_if(definition.chains, [&](const CharacterChain& entry) {
        return entry.id.text() == chain || entry.name == chain;
      });
      if (found == definition.chains.end()) throw Error("invalid_request", "The size chain is not one of the chains");
      definition.size_chain = found->id;
    }
  }
  // The retarget pose's values that differ from rest; validated with the whole definition.
  QJsonArray pose;
  if (present(o, "retarget_pose"))
    pose = items(o, "retarget_pose", static_cast<qsizetype>(kMaximumCharacterPoseValues));
  for (const auto& item : pose) {
    if (!item.isObject()) throw Error("invalid_request", "A retarget pose value is {part, property, value}");
    const auto entry = item.toObject();
    if (!entry.value("value").isDouble()) throw Error("invalid_request", "A retarget pose value is a number");
    definition.retarget_pose.push_back(
        {uuid(entry.value("part")), string(entry, "property", 64).toStdString(), entry.value("value").toDouble()});
  }
  return definition;
}

// Character templates (vecto/core/character_template.hpp): names and structure hints, no object IDs.
constexpr std::array kSides{"none", "left", "right"};  // RigSide order

QJsonObject encode(const CharacterTemplate& pattern) {
  QJsonArray chains;
  for (const auto& chain : pattern.chains) {
    QJsonArray words;
    for (const auto& word : chain.part_words) words.append(text(word));
    chains.append(QJsonObject{{"name", text(chain.name)},
                              {"contact", chain.contact},
                              {"parts", words},
                              {"side", kSides[static_cast<std::size_t>(chain.side)]},
                              {"qualifier", text(chain.qualifier)},
                              {"placement", text(character_placement_name(chain.placement))}});
  }
  return {{"id", text(pattern.id.text())},
          {"name", text(pattern.name)},
          {"size", QJsonObject{{"measure", text(character_size_measure_name(pattern.size))},
                               {"chain", pattern.size == CharacterSizeMeasure::chain
                                             ? QJsonValue(static_cast<qint64>(pattern.size_chain))
                                             : QJsonValue()}}},
          {"chains", chains}};
}

// A whole template; its ID is ignored (Add gives it a new one). The size chain is an index or a chain name.
CharacterTemplate decode_template(const QJsonObject& o) {
  CharacterTemplate pattern;
  pattern.name = name(o);
  for (const auto& item : items(o, "chains", static_cast<qsizetype>(kMaximumCharacterChains))) {
    if (!item.isObject()) throw Error("invalid_request", "A template chain is {name, parts, contact?, side?, qualifier?, placement?}");
    const auto entry = item.toObject();
    CharacterTemplateChain chain;
    chain.name = name(entry);
    for (const auto& word : items(entry, "parts", static_cast<qsizetype>(kMaximumCharacterChainParts))) {
      if (!word.isString() || word.toString().size() > static_cast<qsizetype>(kMaximumCharacterNameBytes))
        throw Error("invalid_request", "A part's words are a bounded string");
      chain.part_words.push_back(word.toString().toStdString());
    }
    if (present(entry, "contact")) {
      if (!entry.value("contact").isBool()) throw Error("invalid_request", "contact is a Boolean");
      chain.contact = entry.value("contact").toBool();
    }
    if (present(entry, "side")) {
      const auto side = string(entry, "side", 8).toStdString();
      const auto found = std::ranges::find(kSides, side);
      if (found == kSides.end()) throw Error("invalid_request", "side is none, left or right");
      chain.side = static_cast<RigSide>(found - kSides.begin());
    }
    if (present(entry, "qualifier"))
      chain.qualifier = string(entry, "qualifier", static_cast<int>(kMaximumCharacterNameBytes)).trimmed().toStdString();
    if (present(entry, "placement")) {
      const auto placement = parse_character_placement(string(entry, "placement", 8).toStdString());
      if (!placement) throw Error("invalid_request", "placement is level, above or below");
      chain.placement = *placement;
    }
    pattern.chains.push_back(std::move(chain));
  }
  if (present(o, "size")) {
    const auto size = object(o, "size");
    const auto measure = parse_character_size_measure(string(size, "measure", 16).toStdString());
    if (!measure) throw Error("invalid_request", "The size measure is rest_height or chain");
    pattern.size = *measure;
    if (*measure == CharacterSizeMeasure::chain) {
      const auto chain = size.value("chain");
      std::optional<std::size_t> index;
      if (chain.isDouble() && chain.toDouble() >= 0 && chain.toDouble() < static_cast<double>(pattern.chains.size()) &&
          chain.toDouble() == std::floor(chain.toDouble()))
        index = static_cast<std::size_t>(chain.toDouble());
      if (chain.isString()) {
        const auto wanted = chain.toString().toStdString();
        const auto found = std::ranges::find(pattern.chains, wanted, &CharacterTemplateChain::name);
        if (found != pattern.chains.end()) index = static_cast<std::size_t>(found - pattern.chains.begin());
      }
      if (!index) throw Error("invalid_request", "The size chain is not one of the template's chains");
      pattern.size_chain = *index;
    }
  }
  return pattern;
}

}  // namespace

QJsonObject describe_characters(EditorServices& editor, const QJsonObject& params) {
  std::vector<std::string> targets;
  for (const auto& item : items(params, "targets", static_cast<qsizetype>(kCharacterTargets)))
    targets.push_back(id_text(item).toStdString());
  const auto native = editor.automation.describe_characters(targets);
  QJsonObject result{{"state", state(native.state)}};
  if (native.refusal) return refused(result, *native.refusal, native.refused);
  QJsonArray characters, undefined;
  for (const auto& view : native.characters) characters.append(encode(view));
  for (const auto& id : native.undefined) undefined.append(text(id));
  result["characters"] = characters;
  result["undefined"] = undefined;
  QJsonArray templates;
  for (const auto& pattern : native.templates) templates.append(encode(pattern));
  result["templates"] = templates;
  return result;
}

QJsonObject suggest_characters(EditorServices& editor, const QJsonObject& params) {
  const auto root = id_text(params.value("root")).toStdString();
  const auto pattern = present(params, "template") ? id_text(params.value("template")).toStdString() : std::string{};
  const auto native =
      editor.automation.suggest_character_chains(root, vecto::ui::windows::installed_rig_synonyms(), pattern);
  QJsonObject result{{"state", state(native.state)}};
  if (native.refusal) return refused(result, *native.refusal, {});
  result["suggestion"] = encode(*native.suggestion);
  return result;
}

bool character_method(const QString& method) { return method == "character_edit"; }

QJsonObject character_mutation(const QJsonObject& params, EditorServices& editor) {
  // GAME-004, GAME-045: a defined character's Game Export settings (automation_export.cpp).
  if (params.value("kind").toString() == "game_character") return game_character_mutation(params, editor);
  // GAME-032: Skins of a defined character (automation_game_skins.cpp).
  if (params.value("kind").toString() == "game_skin") return game_skin_mutation(params, editor);
  const auto expected = state(object(params, "expected"), editor.automation.state());
  CharacterEditRequest request;
  const auto kind = string(params, "kind", 16);
  const auto found = std::ranges::find(kKinds, kind.toStdString());
  if (found == kKinds.end())
    throw Error("invalid_request", "kind is define, set, remove, capture_pose, apply_pose, clear_pose, save_template, "
                                   "rename_template, remove_template or add_template");
  request.kind = static_cast<CharacterEditKind>(found - kKinds.begin());
  // Template edits other than Save name a template, not a character.
  const bool template_only = request.kind == CharacterEditKind::rename_template ||
                             request.kind == CharacterEditKind::remove_template ||
                             request.kind == CharacterEditKind::add_template;
  if (!template_only) request.owner = id_text(params.value("root")).toStdString();
  if (request.kind == CharacterEditKind::rename_template || request.kind == CharacterEditKind::remove_template)
    request.template_id = id_text(params.value("template")).toStdString();
  if (request.kind == CharacterEditKind::save_template || request.kind == CharacterEditKind::rename_template)
    request.name = name(params);
  if (request.kind == CharacterEditKind::add_template) request.character_template = decode_template(object(params, "template"));
  const auto synonyms = vecto::ui::windows::installed_rig_synonyms();
  request.synonyms = &synonyms;
  const bool takes_definition = request.kind == CharacterEditKind::define || request.kind == CharacterEditKind::set;
  if (takes_definition && present(params, "definition")) {
    const auto definition = object(params, "definition");
    request.definition = decode(definition);
    request.retarget_pose_given = present(definition, "retarget_pose");
  }
  const auto native = editor.automation.edit_characters(expected, request);
  QJsonObject result{{"state", state(native.state)}, {"dirty", editor.session.dirty()}};
  if (native.refusal) return refused(result, *native.refusal, native.refused);
  result["status"] = "committed";
  result["committed"] = true;
  result["kind"] = kind;
  if (!native.template_id.empty()) result["template"] = text(native.template_id);
  result["history"] = QJsonObject{{"recorded", native.history_recorded},
                                  {"label", native.history_recorded ? QJsonValue(text(native.label)) : QJsonValue()},
                                  {"stack", "document_undo"}};
  return result;
}

}  // namespace vecto_desktop::automation
