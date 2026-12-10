// GAME-004: the JSON form of a Game Character (format.md section 5), written by hand to
// a stream as the Lottie and sprite-sheet exporters do: one object, chunk names as
// lowercase plural keys, arrays of objects, references by id, a fixed field order and
// the shortest number text that reads back to the same double. Also the atlas PNG, the
// binary form (GAME-007, through the runtime tool library) and the whole export (plan,
// atlas, files, conformance check) on the worker thread.
#include "vecto/application/game_character_export.hpp"

#include "vecto/application/game_character_conformance.hpp"
#include "vecto/application/game_character_mesh.hpp"  // GAME-010
#include "vecto/application/game_character_live_mesh.hpp"  // GAME-011
#include "vecto/application/game_character_corrections.hpp"  // GAME-013
#include "vecto/application/game_character_curve_follow.hpp"  // GAME-014
#include "vecto/application/game_character_sequence.hpp"  // GAME-033
#include "vecto/application/game_character_draw_order.hpp"  // GAME-035
#include "vecto/application/game_character_bake.hpp"  // GAME-040
#include "vecto/application/game_character_pages.hpp"  // GAME-044
#include "vecto/application/game_character_shared_atlas.hpp"  // GAME-044
#include "vecto/core/document_codec.hpp"
#include "vecto/image_io/image_io.hpp"
#include "vecto_runtime_tools/character_data.hpp"

#include <charconv>
#include <cmath>
#include <cstdio>
#include <algorithm>
#include <set>  // GAME-044
#include <stdexcept>

#ifndef VECTO_GAME_EXPORTER_VERSION
#define VECTO_GAME_EXPORTER_VERSION "0"
#endif

namespace vecto::application {
namespace {

constexpr std::string_view kFormatVersion = "0.1";

std::string escaped(std::string_view text) {
  std::string out;
  out.reserve(text.size() + 2);
  for (const char c : text) {
    switch (c) {
      case '"': out += "\\\""; break;
      case '\\': out += "\\\\"; break;
      case '\n': out += "\\n"; break;
      case '\r': out += "\\r"; break;
      case '\t': out += "\\t"; break;
      default:
        if (static_cast<unsigned char>(c) < 0x20) {
          char code[8];
          std::snprintf(code, sizeof code, "\\u%04x", static_cast<unsigned>(static_cast<unsigned char>(c)));
          out += code;
        } else {
          out += c;
        }
    }
  }
  return out;
}

// A JSON value for the canonical layout of runtime/spec/format.md section 7: members in
// the given order, two-space indentation, one member per line; key and event-key objects
// and number arrays on one line; numbers as the shortest text of the 32-bit float.
struct Value final {
  enum class Kind { null, boolean, number, integer, text, array, object, signed_integer /* GAME-031 */ };
  Kind kind{Kind::null};
  bool flag{};
  double number{};
  std::uint64_t whole{};
  std::string string;
  std::vector<Value> items;
  std::vector<std::string> names;  // object member names, parallel to `items`
  bool inline_object{};

  static Value null_value() { return {}; }
  static Value of(bool value) { Value v; v.kind = Kind::boolean; v.flag = value; return v; }
  static Value of(double value) { Value v; v.kind = Kind::number; v.number = value; return v; }
  static Value of_integer(std::uint64_t value) { Value v; v.kind = Kind::integer; v.whole = value; return v; }
  static Value of(std::string_view value) { Value v; v.kind = Kind::text; v.string = value; return v; }
  static Value array() { Value v; v.kind = Kind::array; return v; }
  static Value object(bool on_one_line = false) {
    Value v;
    v.kind = Kind::object;
    v.inline_object = on_one_line;
    return v;
  }
  Value& add(std::string name, Value value) {
    names.push_back(std::move(name));
    items.push_back(std::move(value));
    return *this;
  }
  Value& add(std::string name, double value) { return add(std::move(name), of(value)); }
  Value& add(std::string name, std::string_view value) { return add(std::move(name), of(value)); }
  Value& add(std::string name, const char* value) { return add(std::move(name), of(std::string_view(value))); }
  Value& add_integer(std::string name, std::uint64_t value) { return add(std::move(name), of_integer(value)); }
  Value& add_boolean(std::string name, bool value) { return add(std::move(name), of(value)); }
  // GAME-031: i32 event payloads may be negative.
  std::int64_t signed_whole{};
  Value& add_signed(std::string name, std::int64_t value) {
    Value v;
    v.kind = Kind::signed_integer;
    v.signed_whole = value;
    return add(std::move(name), std::move(v));
  }
  Value& push(Value value) {
    items.push_back(std::move(value));
    return *this;
  }
};

std::string float_text(double value) {
  const auto single = static_cast<float>(value);
  if (!std::isfinite(single)) throw std::invalid_argument("A Game Character number is not finite");
  if (single == 0) return "0";
  char text[32];
  const auto [end, error] = std::to_chars(text, text + sizeof text, single);
  if (error != std::errc{}) throw std::runtime_error("Cannot write a Game Character number");
  return {text, end};
}

void print(std::string& out, const Value& value, int indent) {
  const auto pad = [&](int level) { out.append(std::size_t(level) * 2, ' '); };
  switch (value.kind) {
    case Value::Kind::null: out += "null"; return;
    case Value::Kind::boolean: out += value.flag ? "true" : "false"; return;
    case Value::Kind::number: out += float_text(value.number); return;
    case Value::Kind::integer: out += std::to_string(value.whole); return;
    case Value::Kind::signed_integer: out += std::to_string(value.signed_whole); return;  // GAME-031
    case Value::Kind::text: out += '"' + escaped(value.string) + '"'; return;
    case Value::Kind::array: {
      if (value.items.empty()) {
        out += "[]";
        return;
      }
      const bool scalars = std::ranges::none_of(value.items, [](const Value& item) {
        return item.kind == Value::Kind::object || item.kind == Value::Kind::array;
      });
      if (scalars) {
        out += '[';
        for (std::size_t i = 0; i < value.items.size(); ++i) {
          if (i) out += ", ";
          print(out, value.items[i], indent);
        }
        out += ']';
        return;
      }
      out += "[\n";
      for (std::size_t i = 0; i < value.items.size(); ++i) {
        pad(indent + 1);
        print(out, value.items[i], indent + 1);
        out += i + 1 < value.items.size() ? ",\n" : "\n";
      }
      pad(indent);
      out += ']';
      return;
    }
    case Value::Kind::object: {
      if (value.inline_object) {
        out += '{';
        for (std::size_t i = 0; i < value.items.size(); ++i) {
          if (i) out += ", ";
          out += '"' + value.names[i] + "\": ";
          print(out, value.items[i], indent);
        }
        out += '}';
        return;
      }
      out += "{\n";
      for (std::size_t i = 0; i < value.items.size(); ++i) {
        pad(indent + 1);
        out += '"' + value.names[i] + "\": ";
        print(out, value.items[i], indent + 1);
        out += i + 1 < value.items.size() ? ",\n" : "\n";
      }
      pad(indent);
      out += '}';
      return;
    }
  }
}

Value color_white() {
  auto color = Value::array();
  for (int i = 0; i < 4; ++i) color.push(Value::of(1.0));
  return color;
}

std::string_view blend_name(core::BlendMode mode) {
  switch (mode) {
    case core::BlendMode::add: return "add";
    case core::BlendMode::multiply: return "multiply";
    case core::BlendMode::screen: return "screen";
    default: return "normal";
  }
}

std::string_view interpolation_name(GameCharacterInterpolation value) {
  switch (value) {
    case GameCharacterInterpolation::step: return "step";
    case GameCharacterInterpolation::linear: return "linear";
    case GameCharacterInterpolation::bezier: return "bezier";
  }
  return "linear";
}

Value info(const GameCharacterPlan& plan, const GameCharacterAtlas& atlas, std::string_view source_hash) {
  auto value = Value::object();
  value.add("format_version", kFormatVersion).add("name", plan.name).add("exporter", "Vecto");
  value.add("exporter_version", VECTO_GAME_EXPORTER_VERSION).add("source_hash", source_hash);
  value.add("frame_rate", plan.frame_rate);
  value.add("bounds_x", atlas.rest_bounds.x).add("bounds_y", atlas.rest_bounds.y);
  value.add("bounds_width", atlas.rest_bounds.width).add("bounds_height", atlas.rest_bounds.height);
  // GAME-044: Alpha Straight pages are stored straight with edge bleed.
  value.add("alpha_mode", core::game_character_alpha_name(plan.settings.alpha)).add("export_mode", "cutout");
  return value;
}

Value nodes(const GameCharacterPlan& plan) {
  auto list = Value::array();
  for (const auto& node : plan.nodes) {
    auto value = Value::object();
    value.add("id", node.id.text()).add("name", node.name);
    value.add("parent", node.parent ? Value::of(plan.nodes[*node.parent].id.text()) : Value::null_value());
    // GAME-020: external targets.
    value.add("kind", node.kind == GameCharacterNodeKind::bone              ? "bone"
                      : node.kind == GameCharacterNodeKind::external_target ? "external_target"
                                                                            : "group");
    value.add("translate_x", node.x).add("translate_y", node.y).add("rotate", node.rotation);
    value.add("scale_x", node.scale_x).add("scale_y", node.scale_y);
    if (node.kind == GameCharacterNodeKind::bone) {
      const auto& b = node.bone;
      value.add("length", b.length).add("stretch", b.stretch).add("preserve_area", b.preserve_area);
      value.add("max_width_change", b.max_width_change).add("joint_sharpness", b.joint_sharpness);
      value.add("joint_bias", b.joint_bias).add_boolean("limit", b.limit);
      value.add("limit_min", b.limit_min).add("limit_max", b.limit_max).add("in_front", b.in_front);
    }
    list.push(std::move(value));
  }
  return list;
}

const GameCharacterRegion* region_of(const GameCharacterAtlas& atlas, std::size_t part) {
  const auto found = std::ranges::find(atlas.regions, part, &GameCharacterRegion::part);
  return found == atlas.regions.end() ? nullptr : &*found;
}

// Slots in rest draw order, back to front (the array order is the draw order).
Value slots(const GameCharacterPlan& plan, const GameCharacterAtlas& atlas) {
  auto list = Value::array();
  for (const auto index : atlas.draw_order) {
    const auto& part = plan.parts[index];
    auto value = Value::object();
    value.add("id", part.id.text()).add("name", part.name).add("node", plan.nodes[part.node].id.text());
    value.add("attachment", part.id.text()).add("color", color_white()).add("blend", blend_name(part.blend));
    list.push(std::move(value));
  }
  return list;
}

Value pages(const GameCharacterPlan& plan, const GameCharacterAtlas& atlas, std::string_view atlas_file) {
  // GAME-044: the main Size's pages, then each other Size's (format.md section 21), named after
  // the first page's stem ("<stem>@<scale>x_<n>.png").
  const auto names = game_character_page_names(plan, atlas, atlas_file);
  auto list = Value::array();
  const auto views = game_character_pages(atlas);
  for (std::size_t p = 0; p < views.size(); ++p) {
    const auto& view = views[p];
    auto page = Value::object();
    page.add("path", names[p]).add_integer("width", view.width).add_integer("height", view.height);
    page.add("scale", plan.settings.atlas_scale * view.factor).add("filter", "linear");
    list.push(std::move(page));
  }
  return list;
}

// The attachment origin (pivot) is the centre of the untrimmed image, in its texels.
Value regions(const GameCharacterPlan& plan, const GameCharacterAtlas& atlas) {
  auto list = Value::array();
  for (const auto index : atlas.draw_order) {
    if (const auto* sequence = game_character_sequence_atlas_of(atlas, index)) {
      // GAME-033: the distinct cel pictures of a Drawing Layer, "<id>/<n>" and "<name>/<n>".
      const auto& part = plan.parts[index];
      for (std::size_t picture = 0; picture < sequence->regions.size(); ++picture) {
        const auto& region = sequence->regions[picture];
        const auto suffix = "/" + std::to_string(picture + 1);
        auto value = Value::object();
        value.add("id", part.id.text() + suffix).add("name", part.name + suffix).add_integer("page", region.page);
        value.add_integer("x", region.x).add_integer("y", region.y);
        value.add_integer("width", region.width).add_integer("height", region.height);
        value.add_boolean("rotated", region.rotated);
        value.add_integer("offset_x", region.offset_x).add_integer("offset_y", region.offset_y);
        value.add_integer("original_width", region.original_width);
        value.add_integer("original_height", region.original_height);
        value.add("pivot_x", region.original_width / 2.0).add("pivot_y", region.original_height / 2.0);
        list.push(std::move(value));
      }
      continue;
    }
    const auto& region = *region_of(atlas, index);
    const auto& part = plan.parts[index];
    auto value = Value::object();
    value.add("id", part.id.text()).add("name", part.name).add_integer("page", region.page);  // GAME-044
    value.add_integer("x", region.x).add_integer("y", region.y);
    value.add_integer("width", region.width).add_integer("height", region.height);
    value.add_boolean("rotated", region.rotated);
    value.add_integer("offset_x", region.offset_x).add_integer("offset_y", region.offset_y);
    value.add_integer("original_width", region.original_width);
    value.add_integer("original_height", region.original_height);
    value.add("pivot_x", region.original_width / 2.0).add("pivot_y", region.original_height / 2.0);
    list.push(std::move(value));
  }
  return list;
}

Value attachments(const GameCharacterPlan& plan, const GameCharacterAtlas& atlas) {
  auto list = Value::array();
  for (const auto index : atlas.draw_order) {
    if (const auto* sequence = game_character_sequence_atlas_of(atlas, index)) {
      // GAME-033: a sequence attachment (runtime/spec/format.md, "SEQN"); every cel's picture
      // has the same rotation and scale in its node's frame.
      const auto& part = plan.parts[index];
      const auto* planned = game_character_sequence_of(plan, index);
      const auto& first = sequence->regions.front();
      auto value = Value::object();
      value.add("id", part.id.text()).add("name", part.name).add("kind", "sequence");
      value.add("rotate", first.rotation).add("scale_x", first.scale_x).add("scale_y", first.scale_y);
      value.add("color", color_white());
      std::optional<std::size_t> setup;
      if (planned) setup = planned->setup;
      const bool drawn = setup && *setup < sequence->frames.size() && sequence->frames[*setup].region;
      value.add("setup_frame", drawn ? Value::of_integer(*setup) : Value::null_value());
      auto frames = Value::array();
      for (const auto& frame : sequence->frames) {
        auto entry = Value::object(true);
        entry.add("region", frame.region ? Value::of(part.id.text() + "/" + std::to_string(*frame.region + 1))
                                         : Value::null_value());
        entry.add("x", frame.x).add("y", frame.y);
        frames.push(std::move(entry));
      }
      value.add("frames", std::move(frames));
      list.push(std::move(value));
      continue;
    }
    const auto& region = *region_of(atlas, index);
    const auto& part = plan.parts[index];
    auto value = Value::object();
    if (const auto* mesh = game_character_mesh_of(atlas, index)) {
      // GAME-010: a mesh attachment (runtime/spec/format.md, "MESH", "WGHT").
      value.add("id", part.id.text()).add("name", part.name).add("kind", "mesh").add("region", part.id.text());
      value.add("node", plan.nodes[part.node].id.text()).add("color", color_white());
      auto vertices = Value::array();
      for (const auto& vertex : mesh->vertices) {
        auto row = Value::array();
        for (const float number : vertex) row.push(Value::of(static_cast<double>(number)));
        vertices.push(std::move(row));
      }
      auto triangles = Value::array();
      for (const auto& triangle : mesh->triangles) {
        auto row = Value::array();
        for (const auto corner : triangle) row.push(Value::of_integer(corner));
        triangles.push(std::move(row));
      }
      auto bones = Value::array();
      for (std::size_t bone = 0; bone < mesh->bones.size(); ++bone) {
        auto bind = Value::array();
        for (const float number : mesh->binds[bone]) bind.push(Value::of(static_cast<double>(number)));
        auto entry = Value::object(true);
        entry.add("node", plan.nodes[mesh->bones[bone]].id.text()).add("bind", std::move(bind));
        bones.push(std::move(entry));
      }
      auto weights = Value::array();
      for (std::size_t vertex = 0; !mesh->bones.empty() && vertex < mesh->weights.size(); ++vertex) {
        auto row = Value::array();
        for (std::size_t slot = 0; slot < 4 && mesh->influences[vertex][slot] != 0xFF; ++slot) {
          row.push(Value::of_integer(mesh->influences[vertex][slot]));
          row.push(Value::of(static_cast<double>(mesh->weights[vertex][slot])));
        }
        weights.push(std::move(row));
      }
      value.add("vertices", std::move(vertices)).add("triangles", std::move(triangles));
      value.add("bones", std::move(bones)).add("weights", std::move(weights));
      list.push(std::move(value));
      continue;
    }
    value.add("id", part.id.text()).add("name", part.name).add("kind", "region").add("region", part.id.text());
    value.add("x", region.center_x).add("y", region.center_y).add("rotate", region.rotation);
    value.add("scale_x", region.scale_x).add("scale_y", region.scale_y).add("color", color_white());
    list.push(std::move(value));
  }
  return list;
}

// GAME-031: one definition per event name (game_character_event_table) ...
Value event_definitions(const GameCharacterEventTable& table) {
  auto list = Value::array();
  for (const auto& definition : table.definitions) {
    auto value = Value::object();
    value.add("id", definition.id.text()).add("name", definition.name);
    value.add_signed("integer", definition.integer).add("number", definition.number).add("text", definition.text);
    list.push(std::move(value));
  }
  return list;
}

// ... and per Action its keys: frame, definition, then the payload fields that differ from the
// definition's defaults (numbers compared as the 32-bit floats the file stores).
Value event_keys(const GameCharacterEventTable& table, const GameCharacterAction& action, std::size_t index) {
  auto list = Value::array();
  for (std::size_t key = 0; key < action.events.size(); ++key) {
    const auto& event = action.events[key];
    const auto& definition = table.definitions[table.keys[index][key]];
    auto entry = Value::object(true);
    entry.add("frame", event.frame).add("event", definition.id.text());
    if (event.integer != definition.integer) entry.add_signed("integer", event.integer);
    if (static_cast<float>(event.number) != static_cast<float>(definition.number)) entry.add("number", event.number);
    if (event.text != definition.text) entry.add("text", event.text);
    list.push(std::move(entry));
  }
  return list;
}

Value actions(const GameCharacterPlan& plan, const GameCharacterAtlas& atlas /* GAME-033 */) {
  const auto events = game_character_event_table(plan.actions);  // GAME-031
  auto list = Value::array();
  for (const auto& action : plan.actions) {
    auto value = Value::object();
    value.add("id", action.id.text()).add("name", action.name);
    value.add("frame_rate", action.frame_rate).add("duration", action.duration);
    value.add_boolean("loop", action.loop).add("root_motion_node", Value::null_value());
    auto tracks = Value::array();
    for (const auto& track : action.tracks) {
      if (track.constraint) continue;  // GAME-020: written with the constraint program
      auto keys = Value::array();
      for (const auto& key : track.keys) {
        auto entry = Value::object(true);
        entry.add("frame", key.frame).add("value", key.value).add("interpolation", interpolation_name(key.interpolation));
        if (key.interpolation == GameCharacterInterpolation::bezier) {
          auto curve = Value::array();
          for (const double c : {key.cx1, key.cy1, key.cx2, key.cy2}) curve.push(Value::of(c));
          entry.add("curve", std::move(curve));
        }
        keys.push(std::move(entry));
      }
      auto entry = Value::object();
      entry.add("node", plan.nodes[track.node].id.text()).add("channel", track.channel).add("keys", std::move(keys));
      tracks.push(std::move(entry));
    }
    // GAME-033: Drawing Layer exposures, a step track of frame indices per sequence slot.
    for (const auto& sequence : plan.sequences) {
      const auto found = std::ranges::find(sequence.tracks, action.id, &GameCharacterSequenceTrack::action);
      if (!sequence.sequence || found == sequence.tracks.end() || !game_character_sequence_atlas_of(atlas, sequence.part))
        continue;
      auto keys = Value::array();
      for (const auto& key : found->keys) {
        auto entry = Value::object(true);
        entry.add("frame", key.frame).add("value", key.value).add("interpolation", "step");
        keys.push(std::move(entry));
      }
      auto entry = Value::object();
      entry.add("slot", plan.parts[sequence.part].id.text()).add("channel", "sequence_frame").add("keys", std::move(keys));
      tracks.push(std::move(entry));
    }
    // GAME-031: the Action's event keys.
    const auto index = static_cast<std::size_t>(&action - plan.actions.data());
    value.add("tracks", std::move(tracks)).add("events", event_keys(events, action, index));
    list.push(std::move(value));
  }
  return list;
}

double srgb_decode(double encoded) noexcept {
  return encoded <= 0.04045 ? encoded / 12.92 : std::pow((encoded + 0.055) / 1.055, 2.4);
}

std::string hex64(std::uint64_t value) {
  char text[17];
  std::snprintf(text, sizeof text, "%016llx", static_cast<unsigned long long>(value));
  return text;
}

}  // namespace

std::string game_character_number(double value) { return float_text(value); }

std::string write_game_character_json(const GameCharacterPlan& plan, const GameCharacterAtlas& atlas,
                                      std::string_view atlas_file, std::string_view source_hash) {
  auto root = Value::object();
  root.add("info", info(plan, atlas, source_hash));
  root.add("nodes", nodes(plan));
  root.add("slots", slots(plan, atlas));
  root.add("pages", pages(plan, atlas, atlas_file));
  root.add("regions", regions(plan, atlas));
  root.add("attachments", attachments(plan, atlas));
  root.add("events", event_definitions(game_character_event_table(plan.actions)));  // GAME-031
  root.add("actions", actions(plan, atlas));  // GAME-033: atlas
  std::string out;
  print(out, root, 0);
  out += '\n';
  out = add_game_character_constraints(plan, std::move(out));  // GAME-020
  // GAME-011: Live Mesh adds the "solve" member through the runtime tool library.
  out = add_game_character_solve_json(std::move(out), plan, atlas);
  out = add_game_character_controls(plan, std::move(out));  // GAME-022
  // GAME-014: Curve Follow adds the "curve_follow" member the same way.
  out = add_game_character_curve_follow_json(std::move(out), plan, atlas);
  out = add_game_character_clips(plan, std::move(out));  // GAME-034: unchanged without any
  out = add_game_character_skins_json(std::move(out), plan, atlas);  // GAME-032: Skins
  // GAME-035: Draw Order entries and tracks, only when a part uses Draw Order.
  return add_game_character_draw_order_json(std::move(out), plan, atlas);
}

std::vector<std::uint8_t> encode_game_character_atlas(const GameCharacterAtlas& atlas, std::stop_token stop) {
  return encode_game_character_page(atlas.width, atlas.height, atlas.rgba8, false, std::move(stop));
}

std::vector<std::uint8_t> encode_game_character_page(std::uint32_t width, std::uint32_t height,
                                                     std::span<const std::uint8_t> rgba8, bool straight,
                                                     std::stop_token stop) {
  // GAME-044: a straight page (edge bleed in its transparent texels) is stored byte for byte.
  if (straight) return image_io::encode_png_rgba8(width, height, rgba8, std::move(stop));
  // The PNG encoder takes premultiplied linear pixels and stores straight sRGB 8-bit.
  // Feeding it the straight value that encodes to each stored byte keeps the atlas
  // convention bytes (premultiplied after encoding) unchanged in the file.
  std::vector<color::Pixel> pixels(std::size_t(width) * height);
  for (std::size_t i = 0; i < pixels.size(); ++i) {
    const auto* p = rgba8.data() + i * 4;
    if (p[3] == 0) {
      pixels[i] = {0, 0, 0, 0};
      continue;
    }
    const double alpha = p[3] / 255.0;
    for (std::size_t c = 0; c < 3; ++c) pixels[i][c] = static_cast<float>(alpha * srgb_decode(p[c] / 255.0));
    pixels[i][3] = static_cast<float>(alpha);
  }
  return image_io::encode_png(width, height, pixels, {}, {}, std::move(stop));
}

std::vector<std::filesystem::path> GameCharacterDestinations::files() const {
  std::vector<std::filesystem::path> result;
  for (const auto* file : {&json, &binary, &atlas})
    if (!file->empty()) result.push_back(*file);
  result.insert(result.end(), sizes.begin(), sizes.end());  // GAME-044
  result.insert(result.end(), partners.begin(), partners.end());
  return result;
}

GameCharacterDestinations game_character_destinations(const GameCharacterPlan& plan, const std::filesystem::path& folder,
                                                      GameCharacterOutputs outputs) {
  GameCharacterDestinations result;
  if (outputs.json) result.json = folder / std::filesystem::path(plan.name + ".vchar.json");
  if (outputs.binary) result.binary = folder / std::filesystem::path(plan.name + ".vchar");
  // GAME-044: the first page of every Size (the main Size's is `atlas`), named after the Shared
  // Atlas when there is one, and the partners' files.
  const auto sizes = game_character_atlas_sizes(plan.settings);
  const auto stem = game_character_page_stem(plan);
  result.atlas = folder / std::filesystem::path(
      game_character_page_file(stem, plan.settings.atlas_scale, sizes.front().factor, 0));
  for (std::size_t s = 1; s < sizes.size(); ++s)
    result.sizes.push_back(folder / std::filesystem::path(
        game_character_page_file(stem, plan.settings.atlas_scale, sizes[s].factor, 0)));
  for (const auto& name : plan.partner_names) {
    if (outputs.json) result.partners.push_back(folder / std::filesystem::path(name + ".vchar.json"));
    if (outputs.binary) result.partners.push_back(folder / std::filesystem::path(name + ".vchar"));
  }
  return result;
}

namespace {

// GAME-044: "<stem>@<scale>x_<n>.png" -> its Size's first page "<stem>@<scale>x_0.png".
std::filesystem::path first_page_of(const std::filesystem::path& page) {
  const auto name = page.filename().string();
  const auto underscore = name.rfind('_');
  if (underscore == std::string::npos) return page;
  return page.parent_path() / std::filesystem::path(name.substr(0, underscore) + "_0.png");
}

// Further pages "<prefix>_<n>.png" of a replaced Size, from `from` on, while they exist (the
// pages a previous export of the same character wrote).
void remove_stale_pages(const std::filesystem::path& first, std::size_t from) {
  const auto name = first.filename().string();
  const auto prefix = name.substr(0, name.rfind('_'));
  for (auto index = from;; ++index) {
    const auto stale = first.parent_path() / std::filesystem::path(prefix + "_" + std::to_string(index) + ".png");
    std::error_code error;
    if (!std::filesystem::exists(stale, error) || error) return;
    std::filesystem::remove(stale, error);
    if (error) throw std::runtime_error("Cannot replace the existing destination file");
  }
}

}  // namespace

std::vector<std::filesystem::path> publish_game_character(const GameCharacterFiles& files,
                                                          const GameCharacterDestinations& destinations,
                                                          std::span<const std::filesystem::path> replace,
                                                          std::stop_token stop) {
  for (const auto& file : replace) {
    std::error_code error;
    std::filesystem::remove(file, error);
    if (error) throw std::runtime_error("Cannot replace the existing destination file");
  }
  // GAME-044: the pages after each Size's first. They replace the files of a Size whose first
  // page the user agreed to replace, and stale further pages of that Size go too.
  const auto folder = destinations.atlas.parent_path();
  std::vector<std::filesystem::path> more;
  std::set<std::filesystem::path> firsts{destinations.atlas};
  for (const auto& page : files.more_pages) {
    more.push_back(folder / std::filesystem::path(page.file));
    firsts.insert(first_page_of(more.back()));
  }
  for (const auto& first : firsts)
    if (std::ranges::find(replace, first) != replace.end()) remove_stale_pages(first, 1);
  std::vector<std::filesystem::path> written;
  publish_output(destinations.atlas, files.png, stop);
  written.push_back(destinations.atlas);
  for (std::size_t i = 0; i < files.more_pages.size(); ++i) {
    publish_output(more[i], files.more_pages[i].png, stop);
    written.push_back(more[i]);
  }
  if (!destinations.binary.empty()) {
    publish_output(destinations.binary, files.binary, stop);
    written.push_back(destinations.binary);
  }
  const std::span<const std::uint8_t> json(reinterpret_cast<const std::uint8_t*>(files.json.data()), files.json.size());
  if (!destinations.json.empty()) {
    publish_output(destinations.json, json, stop);
    written.push_back(destinations.json);
  }
  // GAME-044: the Shared Atlas partners' files, next to this character's.
  for (const auto& partner : files.partners) {
    if (!destinations.binary.empty()) {
      const auto file = folder / std::filesystem::path(partner.name + ".vchar");
      publish_output(file, partner.binary, stop);
      written.push_back(file);
    }
    if (!destinations.json.empty()) {
      const auto file = folder / std::filesystem::path(partner.name + ".vchar.json");
      publish_output(file, std::span(reinterpret_cast<const std::uint8_t*>(partner.json.data()), partner.json.size()),
                     stop);
      written.push_back(file);
    }
  }
  return written;
}

std::vector<std::uint8_t> encode_game_character_binary(std::string_view json) {
  vecto_runtime::tools::CharacterData data;
  std::string error;
  if (!vecto_runtime::tools::read_json(json, data, error))
    throw std::runtime_error("The runtime cannot read the exported character: " + error);
  auto binary = vecto_runtime::tools::encode_binary(data);
  vecto_runtime::Character character;
  if (const auto status = vecto_runtime::Character::load(binary, character); !status.ok())
    throw std::runtime_error("The runtime rejects the exported character: " + status.message);
  return binary;
}

GameCharacterExport export_game_character(GameCharacterSnapshot snapshot, std::stop_token stop) {
  // GAME-044: a character with Shared Atlas partners exports with them (game_character_shared_atlas.cpp).
  if (!snapshot.partners.empty()) return export_shared_game_characters(std::move(snapshot), stop);
  GameCharacterExport result;
  result.plan = plan_game_character(snapshot.source, snapshot.root, snapshot.excluded);
  if (!result.plan.exportable()) return result;
  // GAME-040: layers merged, retargeted clips played, footage and Attach constraints sampled.
  result.plan = bake_game_character(snapshot, std::move(result.plan), stop);
  if (!result.plan.exportable()) return result;
  result.atlas = build_game_character_atlas(snapshot, result.plan, stop);
  if (!result.plan.exportable()) return result;
  write_game_character_files(snapshot, result, true, stop);
  return result;
}

void write_game_character_files(GameCharacterSnapshot& snapshot, GameCharacterExport& result, bool pages,
                                std::stop_token stop) {
  if (stop.stop_requested()) throw std::runtime_error("Export cancelled");
  // Exporter provenance: FNV-1a of the saved form of the captured document.
  std::uint64_t hash = 1469598103934665603ULL;
  for (const auto byte : core::DocumentCodec::encode(snapshot.source))
    hash = (hash ^ static_cast<unsigned char>(byte)) * 1099511628211ULL;
  GameCharacterFiles files;
  // GAME-044: the main Size's first page; every Size's pages are named the same way.
  files.atlas_file = game_character_page_file(game_character_page_stem(result.plan), result.plan.settings.atlas_scale,
                                              result.atlas.sizes.front().factor, 0);
  files.json = write_game_character_json(result.plan, result.atlas, files.atlas_file, hex64(hash));
  // GAME-013: Deformation Corrections or Both fits the Live Mesh bindings (game_character_corrections.cpp).
  // GAME-014: and every Weighted binding with Delta Mush, whose truth is Vecto's rest document.
  // GAME-041: the Game Preview's own export skips the fit (its Live Mesh data stays).
  if (snapshot.fit_corrections)
    files.json = fit_game_character_corrections(std::move(files.json), result.plan, result.atlas, snapshot.fit_progress,
                                                stop, &snapshot.rest.document);
  if (pages) encode_game_character_page_files(result.plan, result.atlas, files, stop);  // GAME-044
  files.binary = encode_game_character_binary(files.json);
  // GAME-007: Vecto's own evaluation of every Action frame against the runtime's pose of the binary.
  // A check that cannot run does not block the files; its line says why.
  try {
    auto reference = game_character_reference(snapshot, result.plan, result.atlas, stop);
    result.conformance = check_game_character(reference, files.binary);
    result.reference = std::make_shared<const vecto_runtime::tools::Reference>(std::move(reference));  // GAME-041
  } catch (const std::exception& error) {
    if (stop.stop_requested()) throw;
    GameCharacterConformance failed;
    failed.error = error.what();
    while (!failed.error.empty() && failed.error.back() == '.') failed.error.pop_back();
    result.conformance = std::move(failed);
  }
  // GAME-010: Weighted binding rows state the measured drawn-outline difference.
  note_game_character_mesh_drift(result.plan, *result.conformance);
  result.files = std::move(files);
}

}  // namespace vecto::application
