// The document's "character_templates" member (vecto/core/character_template.hpp).
#include "character_template_codec.hpp"

#include "serialization_json_value.hpp"
#include "vecto/core/character_template.hpp"
#include "vecto/core/document.hpp"

#include <cmath>
#include <sstream>

namespace vecto::core {
namespace {

void text(std::ostream& out, std::string_view value) {
  out << '"';
  for (unsigned char c : value) {
    if (c == '"' || c == '\\') {
      out << '\\' << char(c);
    } else if (c < 32) {
      const char* hex = "0123456789abcdef";
      out << "\\u00" << hex[c >> 4] << hex[c & 15];
    } else {
      out << char(c);
    }
  }
  out << '"';
}

const Json* typed(const Json& object, std::string_view key, Json::Kind kind) {
  const auto* member = object.kind == Json::Kind::object ? object.member(key) : nullptr;
  return member && member->kind == kind ? member : nullptr;
}

std::string_view side_name(RigSide side) {
  switch (side) {
    case RigSide::none: return "none";
    case RigSide::left: return "left";
    case RigSide::right: return "right";
  }
  return "none";
}

std::optional<RigSide> parse_side(std::string_view name) {
  if (name == "none") return RigSide::none;
  if (name == "left") return RigSide::left;
  if (name == "right") return RigSide::right;
  return std::nullopt;
}

std::optional<CharacterTemplateChain> decode_chain(const Json& json) {
  const auto* name = typed(json, "name", Json::Kind::string);
  const auto* contact = typed(json, "contact", Json::Kind::boolean);
  const auto* words = typed(json, "parts", Json::Kind::array);
  const auto* side = typed(json, "side", Json::Kind::string);
  const auto* qualifier = typed(json, "qualifier", Json::Kind::string);
  const auto* placement = typed(json, "placement", Json::Kind::string);
  if (!name || !contact || !words || !side || !qualifier || !placement ||
      words->array.size() > kMaximumCharacterChainParts)
    return std::nullopt;
  const auto parsed_side = parse_side(side->string);
  const auto parsed_placement = parse_character_placement(placement->string);
  if (!parsed_side || !parsed_placement) return std::nullopt;
  CharacterTemplateChain chain;
  chain.name = name->string;
  chain.contact = contact->boolean;
  chain.side = *parsed_side;
  chain.qualifier = qualifier->string;
  chain.placement = *parsed_placement;
  for (const auto& word : words->array) {
    if (word.kind != Json::Kind::string) return std::nullopt;
    chain.part_words.push_back(word.string);
  }
  return chain;
}

std::optional<CharacterTemplate> decode_template(const Json& json) {
  const auto* id = typed(json, "id", Json::Kind::string);
  const auto* name = typed(json, "name", Json::Kind::string);
  const auto* size = typed(json, "size", Json::Kind::string);
  const auto* chains = typed(json, "chains", Json::Kind::array);
  if (!id || !is_uuid_v7(id->string) || !name || !size || !chains || chains->array.size() > kMaximumCharacterChains)
    return std::nullopt;
  const auto measure = parse_character_size_measure(size->string);
  if (!measure) return std::nullopt;
  CharacterTemplate pattern;
  pattern.id = Uuid{id->string};
  pattern.name = name->string;
  pattern.size = measure.value();
  if (pattern.size == CharacterSizeMeasure::chain) {
    const auto* index = typed(json, "size_chain", Json::Kind::number);
    if (!index || !std::isfinite(index->number) || index->number < 0 || index->number != std::floor(index->number) ||
        index->number >= static_cast<double>(kMaximumCharacterChains))
      return std::nullopt;
    pattern.size_chain = static_cast<std::size_t>(index->number);
  }
  for (const auto& encoded : chains->array) {
    auto chain = decode_chain(encoded);
    if (!chain) return std::nullopt;
    pattern.chains.push_back(std::move(*chain));
  }
  return pattern;
}

}  // namespace

std::string encode_character_templates(const Document& document) {
  std::ostringstream out;
  out << '[';
  const auto& all = document.character_templates.all();
  for (std::size_t i = 0; i < all.size(); ++i) {
    const auto& pattern = all[i];
    if (i) out << ',';
    out << "{\"id\":\"" << pattern.id.text() << "\",\"name\":";
    text(out, pattern.name);
    out << ",\"size\":\"" << character_size_measure_name(pattern.size) << '"';
    if (pattern.size == CharacterSizeMeasure::chain) out << ",\"size_chain\":" << pattern.size_chain;
    out << ",\"chains\":[";
    for (std::size_t c = 0; c < pattern.chains.size(); ++c) {
      const auto& chain = pattern.chains[c];
      if (c) out << ',';
      out << "{\"name\":";
      text(out, chain.name);
      out << ",\"contact\":" << (chain.contact ? "true" : "false") << ",\"parts\":[";
      for (std::size_t p = 0; p < chain.part_words.size(); ++p) {
        if (p) out << ',';
        text(out, chain.part_words[p]);
      }
      out << "],\"side\":\"" << side_name(chain.side) << "\",\"qualifier\":";
      text(out, chain.qualifier);
      out << ",\"placement\":\"" << character_placement_name(chain.placement) << "\"}";
    }
    out << "]}";
  }
  out << ']';
  return out.str();
}

bool decode_character_templates(Document& document, const Json& json, std::string& error) {
  error = "invalid character template";
  if (json.kind != Json::Kind::array) return false;
  for (const auto& encoded : json.array) {
    auto pattern = decode_template(encoded);
    if (!pattern || !document.character_templates.restore(std::move(*pattern))) return false;
  }
  error.clear();
  return true;
}

}  // namespace vecto::core
