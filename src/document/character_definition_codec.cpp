// The document's "characters" member (vecto/core/character_definition.hpp).
#include "character_definition_codec.hpp"

#include "serialization_json_value.hpp"
#include "vecto/core/character_definition.hpp"
#include "vecto/core/document.hpp"

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <sstream>

namespace vecto::core {
namespace {

void text(std::ostream& out, std::string_view value) {
  out << '"';
  for (unsigned char c : value) {
    if (c == '"' || c == '\\') out << '\\' << char(c);
    else if (c < 32) { const char* hex = "0123456789abcdef"; out << "\\u00" << hex[c >> 4] << hex[c & 15]; }
    else out << char(c);
  }
  out << '"';
}

const Json* typed(const Json& object, std::string_view key, Json::Kind kind) {
  const auto* member = object.kind == Json::Kind::object ? object.member(key) : nullptr;
  return member && member->kind == kind ? member : nullptr;
}

std::optional<Uuid> id(const Json& object, std::string_view key) {
  const auto* value = typed(object, key, Json::Kind::string);
  if (!value || !is_uuid_v7(value->string)) return std::nullopt;
  return Uuid{value->string};
}

std::optional<std::string> name(const Json& object, std::string_view key) {
  const auto* value = typed(object, key, Json::Kind::string);
  if (!value || value->string.empty() || value->string.size() > kMaximumCharacterNameBytes) return std::nullopt;
  return value->string;
}

std::optional<CharacterChain> decode_chain(const Json& json) {
  const auto chain_id = id(json, "id");
  const auto chain_name = name(json, "name");
  const auto* parts = typed(json, "parts", Json::Kind::array);
  const auto* contact = typed(json, "contact", Json::Kind::boolean);
  if (!chain_id || !chain_name || !parts || !contact || parts->array.size() > kMaximumCharacterChainParts)
    return std::nullopt;
  CharacterChain chain{*chain_id, *chain_name, {}, contact->boolean};
  for (const auto& part : parts->array) {
    if (part.kind != Json::Kind::string || !is_uuid_v7(part.string)) return std::nullopt;
    chain.parts.emplace_back(part.string);
  }
  return chain;
}

std::optional<std::vector<CharacterPoseValue>> decode_pose(const Json& json) {
  if (json.kind != Json::Kind::array || json.array.size() > kMaximumCharacterPoseValues) return std::nullopt;
  std::vector<CharacterPoseValue> pose;
  for (const auto& encoded : json.array) {
    const auto part = id(encoded, "part");
    const auto* property = typed(encoded, "property", Json::Kind::string);
    const auto* value = typed(encoded, "value", Json::Kind::number);
    if (!part || !property || !value || !std::isfinite(value->number)) return std::nullopt;
    pose.push_back({*part, property->string, value->number});
  }
  return pose;
}

// GAME-045: the character's Game Export settings; a missing field keeps its default.
std::optional<GameCharacterIntent> decode_game_export(const Json& json) {
  if (json.kind != Json::Kind::object) return std::nullopt;
  GameCharacterIntent settings;
  if (json.member("output_name")) {
    const auto* value = typed(json, "output_name", Json::Kind::string);
    if (!value) return std::nullopt;
    settings.output_name = value->string;
  }
  if (json.member("atlas_scale")) {
    const auto* value = typed(json, "atlas_scale", Json::Kind::number);
    if (!value) return std::nullopt;
    settings.atlas_scale = value->number;
  }
  if (json.member("padding")) {
    const auto* value = typed(json, "padding", Json::Kind::number);
    if (!value || !(value->number >= 0) || value->number > kGameCharacterMaximumPadding ||
        value->number != std::floor(value->number))
      return std::nullopt;
    settings.padding = static_cast<std::uint32_t>(value->number);
  }
  if (json.member("deformation")) {
    const auto* value = typed(json, "deformation", Json::Kind::string);
    if (!value || !parse_game_character_deformation(value->string, settings.deformation)) return std::nullopt;
  }
  if (json.member("tolerance")) {
    const auto* value = typed(json, "tolerance", Json::Kind::number);
    if (!value) return std::nullopt;
    settings.tolerance = value->number;
  }
  // GAME-044: the atlas options.
  if (json.member("sizes")) {
    const auto* value = typed(json, "sizes", Json::Kind::array);
    if (!value) return std::nullopt;
    settings.sizes = 0;
    for (const auto& size : value->array) {
      std::uint8_t bit = 0;
      for (const auto candidate : {kGameCharacterSizeHalf, kGameCharacterSizeOne, kGameCharacterSizeDouble})
        if (size.kind == Json::Kind::number && size.number == game_character_size_factor(candidate)) bit = candidate;
      if (bit == 0 || (settings.sizes & bit) != 0) return std::nullopt;
      settings.sizes = static_cast<std::uint8_t>(settings.sizes | bit);
    }
  }
  if (json.member("page_size")) {
    const auto* value = typed(json, "page_size", Json::Kind::number);
    if (!value || !(value->number >= 0) || value->number > 65536 || value->number != std::floor(value->number))
      return std::nullopt;
    settings.page_size = static_cast<std::uint32_t>(value->number);
  }
  if (json.member("alpha")) {
    const auto* value = typed(json, "alpha", Json::Kind::string);
    if (!value || !parse_game_character_alpha(value->string, settings.alpha)) return std::nullopt;
  }
  if (json.member("shared_atlas")) {
    const auto* value = typed(json, "shared_atlas", Json::Kind::string);
    if (!value) return std::nullopt;
    settings.shared_atlas = value->string;
  }
  // GAME-032: the Skins (layer and drawing pairs by id) and Active Skin's base value.
  if (json.member("skins")) {
    const auto* list = typed(json, "skins", Json::Kind::array);
    if (!list || list->array.size() > kGameCharacterMaximumSkins) return std::nullopt;
    for (const auto& encoded : list->array) {
      const auto skin_id = id(encoded, "id");
      const auto* skin_name = typed(encoded, "name", Json::Kind::string);
      const auto* entries = typed(encoded, "entries", Json::Kind::array);
      if (!skin_id || !skin_name || !entries) return std::nullopt;
      GameCharacterSkin skin{*skin_id, skin_name->string, {}};
      for (const auto& entry : entries->array) {
        const auto layer = id(entry, "layer");
        const auto drawing = id(entry, "drawing");
        if (!layer || !drawing) return std::nullopt;
        skin.entries.push_back({*layer, *drawing});
      }
      settings.skins.push_back(std::move(skin));
    }
  }
  if (json.member("active_skin")) {
    const auto active = id(json, "active_skin");
    if (!active) return std::nullopt;
    settings.active_skin = *active;
  }
  if (!valid_game_character(settings)) return std::nullopt;
  return settings;
}

std::optional<CharacterDefinition> decode_definition(const Json& json) {
  const auto owner = id(json, "owner");
  const auto* size = typed(json, "size", Json::Kind::string);
  const auto measure = size ? parse_character_size_measure(size->string) : std::nullopt;
  const auto* chains = typed(json, "chains", Json::Kind::array);
  if (!owner || !measure || !chains || chains->array.size() > kMaximumCharacterChains) return std::nullopt;
  CharacterDefinition definition{*owner, {}, *measure, {}, {}, {}, {}};
  if (json.member("root_part")) {
    const auto root = id(json, "root_part");
    if (!root) return std::nullopt;
    definition.root_part = *root;
  }
  if (*measure == CharacterSizeMeasure::chain) {
    const auto chain = id(json, "size_chain");
    if (!chain) return std::nullopt;
    definition.size_chain = *chain;
  }
  for (const auto& encoded : chains->array) {
    auto chain = decode_chain(encoded);
    if (!chain) return std::nullopt;
    definition.chains.push_back(std::move(*chain));
  }
  if (const auto* encoded = json.member("retarget_pose")) {
    auto pose = decode_pose(*encoded);
    if (!pose) return std::nullopt;
    definition.retarget_pose = std::move(*pose);
  }
  if (const auto* encoded = json.member("game_export")) {
    auto settings = decode_game_export(*encoded);
    if (!settings) return std::nullopt;
    definition.game_export = std::move(*settings);
  }
  return definition;
}

// GAME-045: only the settings that differ from the defaults, so a character without Game
// Export settings keeps its bytes.
void encode_game_export(std::ostream& out, const GameCharacterIntent& settings) {
  const GameCharacterIntent defaults;
  if (settings == defaults) return;
  out << ",\"game_export\":{";
  bool first = true;
  const auto key = [&](std::string_view name) {
    out << (first ? "" : ",") << '"' << name << "\":";
    first = false;
  };
  if (settings.output_name != defaults.output_name) {
    key("output_name");
    text(out, settings.output_name);
  }
  if (settings.atlas_scale != defaults.atlas_scale) {
    key("atlas_scale");
    out << settings.atlas_scale;
  }
  if (settings.padding != defaults.padding) {
    key("padding");
    out << settings.padding;
  }
  if (settings.deformation != defaults.deformation) {
    key("deformation");
    text(out, game_character_deformation_name(settings.deformation));
  }
  if (settings.tolerance != defaults.tolerance) {
    key("tolerance");
    out << settings.tolerance;
  }
  // GAME-044: the atlas options, each only when not its default.
  if (settings.sizes != defaults.sizes) {
    key("sizes");
    out << '[';
    bool first_size = true;
    for (const auto bit : {kGameCharacterSizeHalf, kGameCharacterSizeOne, kGameCharacterSizeDouble}) {
      if ((settings.sizes & bit) == 0) continue;
      if (!first_size) out << ',';
      first_size = false;
      out << game_character_size_factor(bit);
    }
    out << ']';
  }
  if (settings.page_size != defaults.page_size) {
    key("page_size");
    out << settings.page_size;
  }
  if (settings.alpha != defaults.alpha) {
    key("alpha");
    text(out, game_character_alpha_name(settings.alpha));
  }
  if (settings.shared_atlas != defaults.shared_atlas) {
    key("shared_atlas");
    text(out, settings.shared_atlas);
  }
  // GAME-032: Skins and Active Skin, only when there are Skins.
  if (!settings.skins.empty()) {
    key("skins");
    out << '[';
    for (std::size_t s = 0; s < settings.skins.size(); ++s) {
      const auto& skin = settings.skins[s];
      out << (s ? "," : "") << "{\"id\":\"" << skin.id.text() << "\",\"name\":";
      text(out, skin.name);
      out << ",\"entries\":[";
      for (std::size_t e = 0; e < skin.entries.size(); ++e)
        out << (e ? "," : "") << "{\"layer\":\"" << skin.entries[e].layer.text() << "\",\"drawing\":\""
            << skin.entries[e].drawing.text() << "\"}";
      out << "]}";
    }
    out << ']';
  }
  if (!settings.active_skin.empty()) {
    key("active_skin");
    out << '"' << settings.active_skin.text() << '"';
  }
  out << '}';
}

}  // namespace

std::string encode_character_definitions(const Document& document) {
  std::ostringstream out;
  out << std::setprecision(17) << '[';
  const auto& all = document.characters.all();
  for (std::size_t i = 0; i < all.size(); ++i) {
    const auto& definition = all[i];
    if (i) out << ',';
    out << "{\"owner\":\"" << definition.owner.text() << '"';
    if (!definition.root_part.empty()) out << ",\"root_part\":\"" << definition.root_part.text() << '"';
    out << ",\"size\":\"" << character_size_measure_name(definition.size) << '"';
    if (definition.size == CharacterSizeMeasure::chain) out << ",\"size_chain\":\"" << definition.size_chain.text() << '"';
    out << ",\"chains\":[";
    for (std::size_t c = 0; c < definition.chains.size(); ++c) {
      const auto& chain = definition.chains[c];
      if (c) out << ',';
      out << "{\"id\":\"" << chain.id.text() << "\",\"name\":";
      text(out, chain.name);
      out << ",\"parts\":[";
      for (std::size_t p = 0; p < chain.parts.size(); ++p) out << (p ? "," : "") << '"' << chain.parts[p].text() << '"';
      out << "],\"contact\":" << (chain.contact ? "true" : "false") << '}';
    }
    out << ']';
    if (!definition.retarget_pose.empty()) {
      out << ",\"retarget_pose\":[";
      for (std::size_t v = 0; v < definition.retarget_pose.size(); ++v) {
        const auto& value = definition.retarget_pose[v];
        if (v) out << ',';
        out << "{\"part\":\"" << value.part.text() << "\",\"property\":";
        text(out, value.property);
        out << ",\"value\":" << value.value << '}';
      }
      out << ']';
    }
    encode_game_export(out, definition.game_export);
    out << '}';
  }
  out << ']';
  return out.str();
}

bool decode_character_definitions(Document& document, const Json& json, std::string& error) {
  error = "invalid character definition";
  if (json.kind != Json::Kind::array) return false;
  for (const auto& encoded : json.array) {
    auto definition = decode_definition(encoded);
    if (!definition || !document.characters.restore(std::move(*definition))) return false;
  }
  error.clear();
  return true;
}

}  // namespace vecto::core
