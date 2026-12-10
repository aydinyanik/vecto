// Rig name normalisation and the starter synonym list (vecto/core/rig_name_words.hpp).
#include "vecto/core/rig_name_words.hpp"

#include "serialization_json_value.hpp"
#include "vecto/core/document_algorithms.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <sstream>

namespace {
using vecto::core::is_finite;
#include "serialization_json.hpp"
}  // namespace

namespace vecto::core {
namespace {

// The starter list. Each row: canonical word, chain, comma-separated synonyms. Covers
// common game and film skeleton conventions, 2D cutout rigs, animals and vehicles.
struct StarterRow {
  const char* word;
  const char* chain;
  const char* synonyms;
};

constexpr StarterRow kStarterGroups[] = {
  // Body centre.
  {"hips", "root", "hips, hip, pelvis, root, cog, centre of gravity, center of gravity, center, centre, master, "
                   "torso root, body root"},
  {"spine", "spine", "spine, back, abdomen, belly, waist, lower back, lumbar, loin, loins, torso, body"},
  {"chest", "spine", "chest, upper chest, ribcage, rib cage, ribs, thorax, upper back, upper body, withers, breastbone"},
  {"rump", "spine", "rump, croup, haunches"},
  {"neck", "neck", "neck, cervical, neck base, upper neck, lower neck"},
  {"head", "head", "head, skull, cranium, head top, headtop, muzzle, snout, beak, bill, face"},
  {"jaw", "jaw", "jaw, chin, mandible, lower jaw, mouth"},
  {"eye", "eye", "eye, eyeball, eye ball, pupil"},
  {"ear", "ear", "ear"},
  // Arms.
  {"clavicle", "arm", "clavicle, collar, collar bone, collarbone, shoulder, scapula, shoulder blade"},
  {"upper arm", "arm", "upper arm, upperarm, up arm, uparm, arm upper, arm up, arm, bicep, biceps, humerus, "
                       "brachium"},
  {"forearm", "arm", "forearm, fore arm, lower arm, lowerarm, low arm, lowarm, arm lower, arm low, elbow, "
                     "radius, ulna"},
  {"hand", "arm", "hand, wrist, palm, manus"},
  {"thumb", "thumb", "thumb, pollex"},
  {"index", "index", "index, index finger, pointer, forefinger"},
  {"middle", "middle", "middle, middle finger"},
  {"ring", "ring", "ring, ring finger"},
  {"pinky", "pinky", "pinky, pinkie, little, little finger, small finger"},
  {"finger", "finger", "finger, fingers, digit, claw, talon"},
  // Legs.
  {"thigh", "leg", "thigh, upper leg, upperleg, up leg, upleg, leg upper, leg up, femur, hip joint, stifle"},
  {"shin", "leg", "shin, calf, lower leg, lowerleg, low leg, lowleg, leg lower, leg low, leg, knee, shank, tibia, "
                  "crus, gaskin, cannon, hock"},
  {"foot", "leg", "foot, feet, ankle, heel, paw, hoof, pes, fetlock, pastern"},
  {"toe", "leg", "toe, toes, toe base, toebase, ball, ball of foot, toe tip, toetip"},
  // Animals.
  {"tail", "tail", "tail, tail base, tailbase, tail tip, tailtip, caudal"},
  {"wing", "wing", "wing, pinion, wing tip, wingtip, feather, feathers, primaries, secondaries"},
  {"fin", "fin", "fin, flipper, dorsal, pectoral, caudal fin, fluke"},
  {"tentacle", "tentacle", "tentacle, tendril, arm tentacle"},
  {"antenna", "antenna", "antenna, antennae, feeler"},
  {"horn", "horn", "horn, antler, tusk"},
  // Vehicles.
  {"chassis", "root", "chassis, frame, hull, fuselage, car body, vehicle, bodywork"},
  {"suspension", "wheel", "suspension, shock, shock absorber, strut, spring, damper, swing arm, swingarm, wishbone"},
  {"axle", "wheel", "axle, hub, spindle"},
  {"wheel", "wheel", "wheel, tire, tyre, rim"},
  {"steering", "steering", "steering, steering wheel, handlebar, handlebars, fork, yoke"},
  {"door", "door", "door, hatch, canopy"},
  {"hood", "hood", "hood, bonnet, engine cover"},
  {"trunk", "trunk", "trunk, boot lid, tailgate, rear hatch"},
  {"rotor", "rotor", "rotor, propeller, prop, blade, blades, fan, turbine"},
  {"turret", "turret", "turret, gun, barrel, cannon barrel"},
  {"boom", "boom", "boom, dipper, stick, bucket, crane arm, jib"},
  {"track", "track", "track, tread, caterpillar"},
  {"pedal", "pedal", "pedal, crank, chainring"},
  {"flap", "flap", "flap, aileron, elevator, rudder, spoiler"},
};

constexpr StarterRow kStarterQualifiers[] = {
  {"front", "", "front, fore, forward, anterior, fwd"},
  {"hind", "", "hind, back, rear, posterior, aft"},
};

constexpr const char* kStarterIgnored =
    "jnt, joint, jt, bone, bn, def, deform, drv, driver, ctrl, ctl, control, con, grp, group, mch, org, null, offset, "
    "zero, end, tip, fk, ik, bind, skin, geo, mesh, art, sprite, layer, bip, biped, mixamorig, rig, pivot, pv, twist, "
    "roll, helper, socket, nub";

// Lower-case letters and digits only: "Upper Leg" and "upper_leg" are "upperleg".
std::string compact(std::string_view text) {
  std::string result;
  for (unsigned char c : text)
    if (std::isalnum(c)) result.push_back(static_cast<char>(std::tolower(c)));
  return result;
}

std::vector<std::string> list(std::string_view text) {
  std::vector<std::string> result;
  std::size_t start = 0;
  while (start <= text.size()) {
    const auto end = std::min(text.find(',', start), text.size());
    auto item = compact(text.substr(start, end - start));
    if (!item.empty() && std::ranges::find(result, item) == result.end()) result.push_back(std::move(item));
    start = end + 1;
  }
  return result;
}

RigSynonyms make_starter() {
  RigSynonyms result;
  for (const auto& row : kStarterGroups) result.groups.push_back({row.word, row.chain, list(row.synonyms)});
  for (const auto& row : kStarterQualifiers) result.qualifiers.push_back({row.word, list(row.synonyms)});
  result.ignored = list(kStarterIgnored);
  return result;
}

bool digits(std::string_view word) {
  return !word.empty() && std::ranges::all_of(word, [](unsigned char c) { return std::isdigit(c); });
}

// Words of a name: separators, camelCase ("LeftUpLeg", "IKArm") and letter/digit changes split.
std::vector<std::string> split(std::string_view name) {
  // A namespace or path prefix ("mixamorig:Hips", "rig|arm") is not part of the name.
  if (const auto at = name.find_last_of(":|"); at != std::string_view::npos) name = name.substr(at + 1);
  std::vector<std::string> words;
  std::string current;
  const auto flush = [&] {
    if (!current.empty()) words.push_back(std::move(current));
    current.clear();
  };
  for (std::size_t i = 0; i < name.size(); ++i) {
    const auto c = static_cast<unsigned char>(name[i]);
    if (!std::isalnum(c)) {
      flush();
      continue;
    }
    if (!current.empty()) {
      const auto previous = static_cast<unsigned char>(name[i - 1]);
      const bool next_lower = i + 1 < name.size() && std::islower(static_cast<unsigned char>(name[i + 1]));
      const bool case_break = std::isupper(c) && (std::islower(previous) || (std::isupper(previous) && next_lower));
      const bool digit_break = std::isdigit(c) != std::isdigit(previous);
      if (case_break || digit_break) flush();
    }
    current.push_back(static_cast<char>(std::tolower(c)));
  }
  flush();
  return words;
}

struct SideToken {
  std::string_view word;
  RigSide side;
  std::string_view qualifier;
};
// Side tokens at either end of a name; quadruped and vehicle corners also name the front or hind (rear) pair.
constexpr SideToken kSideTokens[] = {
  {"l", RigSide::left, ""}, {"lt", RigSide::left, ""}, {"r", RigSide::right, ""}, {"rt", RigSide::right, ""},
  {"rgt", RigSide::right, ""}, {"lf", RigSide::left, "front"}, {"fl", RigSide::left, "front"},
  {"rf", RigSide::right, "front"}, {"fr", RigSide::right, "front"}, {"lh", RigSide::left, "hind"},
  {"hl", RigSide::left, "hind"}, {"rh", RigSide::right, "hind"}, {"hr", RigSide::right, "hind"},
  {"lb", RigSide::left, "hind"}, {"bl", RigSide::left, "hind"}, {"rb", RigSide::right, "hind"},
  {"br", RigSide::right, "hind"}, {"rl", RigSide::left, "hind"}, {"lr", RigSide::left, "hind"},
  {"rr", RigSide::right, "hind"},
};

std::optional<SideToken> side_word(std::string_view word, bool at_end) {
  if (word == "left") return SideToken{word, RigSide::left, ""};
  if (word == "right") return SideToken{word, RigSide::right, ""};
  if (!at_end) return std::nullopt;
  for (const auto& token : kSideTokens)
    if (token.word == word) return token;
  return std::nullopt;
}

bool contains(const std::vector<std::string>& words, std::string_view word) {
  return std::ranges::find(words, word) != words.end();
}

}  // namespace

const RigSynonyms& starter_rig_synonyms() {
  static const RigSynonyms starter = make_starter();
  return starter;
}

RigNameWords rig_name_words(std::string_view name, const RigSynonyms& synonyms) {
  RigNameWords result;
  auto words = split(name);
  std::erase_if(words, [&](const std::string& word) { return contains(synonyms.ignored, word); });
  // A trailing number is the index, also before a side suffix ("Arm.001.L", "Arm.L.001").
  const auto last = words.size();
  if (last && digits(words[last - 1])) {
    if (words[last - 1].size() <= 6) result.index = std::stoi(words[last - 1]);
  } else if (last >= 2 && digits(words[last - 2]) && side_word(words[last - 1], true) && words[last - 2].size() <= 6) {
    result.index = std::stoi(words[last - 2]);
  }
  // Other numbers carry no meaning ("Bip01 L Thigh").
  std::erase_if(words, [](const std::string& word) { return digits(word); });
  // Side tokens: Left and Right anywhere, short tokens at either end.
  for (std::size_t i = 0; i < words.size(); ++i) {
    const bool at_end = i == 0 || i + 1 == words.size();
    if (const auto side = side_word(words[i], at_end)) {
      result.side = side->side;
      result.qualifier = side->qualifier;
      words.erase(words.begin() + static_cast<std::ptrdiff_t>(i));
      break;
    }
  }
  result.words = std::move(words);
  return result;
}

RigNameMeaning rig_name_meaning(std::string_view name, const RigSynonyms& synonyms) {
  const auto parsed = rig_name_words(name, synonyms);
  RigNameMeaning result{nullptr, {}, parsed.side, parsed.index};
  const auto& words = parsed.words;
  const auto group_of = [&](const std::string& key) -> const RigSynonymGroup* {
    for (const auto& group : synonyms.groups)
      if (contains(group.synonyms, key)) return &group;
    return nullptr;
  };
  // The longest run of words that names a group; among equal runs, the last (head noun).
  std::size_t first = 0, last = 0;
  for (std::size_t length = words.size(); length > 0 && !result.group; --length)
    for (std::size_t start = words.size() - length + 1; start-- > 0;) {
      std::string key;
      for (std::size_t i = start; i < start + length; ++i) key += words[i];
      if (const auto* group = group_of(key)) {
        result.group = group;
        first = start;
        last = start + length;
        break;
      }
    }
  if (!result.group) return result;
  result.qualifier = parsed.qualifier;
  for (std::size_t i = 0; i < words.size() && result.qualifier.empty(); ++i) {
    if (i >= first && i < last) continue;
    for (const auto& qualifier : synonyms.qualifiers)
      if (contains(qualifier.synonyms, words[i])) {
        result.qualifier = qualifier.word;
        break;
      }
  }
  return result;
}

std::string encode_rig_synonyms(const RigSynonyms& synonyms) {
  std::ostringstream out;
  const auto text = [&](std::string_view value) {
    out << '"';
    for (unsigned char c : value) {
      if (c == '"' || c == '\\') out << '\\' << char(c);
      else if (c >= 32) out << char(c);
    }
    out << '"';
  };
  const auto words = [&](const std::vector<std::string>& list) {
    out << '[';
    for (std::size_t i = 0; i < list.size(); ++i) {
      if (i) out << ", ";
      text(list[i]);
    }
    out << ']';
  };
  out << "{\n  \"format\": \"vecto.rig-synonyms\",\n  \"version\": 1,\n  \"groups\": [";
  for (std::size_t i = 0; i < synonyms.groups.size(); ++i) {
    const auto& group = synonyms.groups[i];
    out << (i ? ",\n    " : "\n    ") << "{\"word\": ";
    text(group.word);
    out << ", \"chain\": ";
    text(group.chain);
    out << ", \"synonyms\": ";
    words(group.synonyms);
    out << '}';
  }
  out << "\n  ],\n  \"qualifiers\": [";
  for (std::size_t i = 0; i < synonyms.qualifiers.size(); ++i) {
    out << (i ? ",\n    " : "\n    ") << "{\"word\": ";
    text(synonyms.qualifiers[i].word);
    out << ", \"synonyms\": ";
    words(synonyms.qualifiers[i].synonyms);
    out << '}';
  }
  out << "\n  ],\n  \"ignored\": ";
  words(synonyms.ignored);
  out << "\n}\n";
  return out.str();
}

std::optional<RigSynonyms> decode_rig_synonyms(std::string_view source, std::string& error) {
  Json root;
  if (!JsonParser(source).parse(root, error)) return std::nullopt;
  error = "Not a Vecto synonym list";
  const auto* format = root.member("format");
  if (root.kind != Json::Kind::object || !format || format->string != "vecto.rig-synonyms") return std::nullopt;
  std::size_t total = 0;
  const auto words = [&](const Json* json, std::vector<std::string>& out) {
    if (!json || json->kind != Json::Kind::array) return false;
    for (const auto& item : json->array) {
      if (item.kind != Json::Kind::string || ++total > kMaximumRigSynonymWords) return false;
      if (auto word = compact(item.string); !word.empty() && !contains(out, word)) out.push_back(std::move(word));
    }
    return true;
  };
  const auto label = [](const Json* json) -> std::optional<std::string> {
    if (!json || json->kind != Json::Kind::string || json->string.size() > 64) return std::nullopt;
    return json->string;
  };
  RigSynonyms result;
  const auto* groups = root.member("groups");
  const auto* qualifiers = root.member("qualifiers");
  if (!groups || groups->kind != Json::Kind::array || groups->array.size() > kMaximumRigSynonymGroups) return std::nullopt;
  for (const auto& item : groups->array) {
    RigSynonymGroup group;
    const auto word = label(item.member("word"));
    const auto chain = label(item.member("chain"));
    if (item.kind != Json::Kind::object || !word || word->empty() || !chain || !words(item.member("synonyms"), group.synonyms))
      return std::nullopt;
    group.word = *word;
    group.chain = *chain;
    result.groups.push_back(std::move(group));
  }
  if (qualifiers) {
    if (qualifiers->kind != Json::Kind::array || qualifiers->array.size() > kMaximumRigSynonymGroups) return std::nullopt;
    for (const auto& item : qualifiers->array) {
      RigQualifier qualifier;
      const auto word = label(item.member("word"));
      if (item.kind != Json::Kind::object || !word || word->empty() || !words(item.member("synonyms"), qualifier.synonyms))
        return std::nullopt;
      qualifier.word = *word;
      result.qualifiers.push_back(std::move(qualifier));
    }
  }
  if (const auto* ignored = root.member("ignored"); ignored && !words(ignored, result.ignored)) return std::nullopt;
  error.clear();
  return result;
}

}  // namespace vecto::core
