#include "preset_input_codec.hpp"
#include "serialization_json_value.hpp"
#include <ostream>
#include <unordered_set>
namespace vecto::core {
namespace {
void text(std::ostream& out, const std::string& value) {
  out << '"';
  for (unsigned char c : value) {
    if (c == '"' || c == '\\') out << '\\' << char(c);
    else if (c < 32) { constexpr char hex[] = "0123456789abcdef"; out << "\\u00" << hex[c >> 4] << hex[c & 15]; }
    else out << char(c);
  }
  out << '"';
}
void ids(std::ostream& out, const std::vector<Uuid>& values) {
  out << '[';
  for (std::size_t i = 0; i < values.size(); ++i) { if (i) out << ','; text(out, values[i].text()); }
  out << ']';
}
bool string(const Json& j, const char* key, std::string& value) {
  const auto* field = j.member(key);
  if (!field || field->kind != Json::Kind::string || field->string.size() > 4096) return false;
  value = field->string; return true;
}
bool id(const Json& j, const char* key, Uuid& value) {
  std::string s; if (!string(j, key, s) || !is_uuid_v7(s)) return false;
  value = Uuid{s}; return true;
}
bool flag(const Json& j, const char* key, bool& value) {
  const auto* field = j.member(key); if (!field || field->kind != Json::Kind::boolean) return false;
  value = field->boolean; return true;
}
bool read_ids(const Json& j, const char* key, std::vector<Uuid>& values) {
  const auto* list = j.member(key);
  if (!list || list->kind != Json::Kind::array || list->array.size() > 100000) return false;
  std::unordered_set<Uuid> unique;
  for (const auto& v : list->array) {
    if (v.kind != Json::Kind::string || !is_uuid_v7(v.string) || !unique.insert(Uuid{v.string}).second) return false;
    values.emplace_back(v.string);
  }
  return true;
}
}
void encode_preset_inputs(std::ostream& out, const std::vector<PresetPlacement>& presets) {
  out << '[';
  for (std::size_t p = 0; p < presets.size(); ++p) {
    if (p) out << ',';
    const auto& preset = presets[p];
    out << "{\"id\":"; text(out, preset.id.text()); out << ",\"name\":"; text(out, preset.name);
    out << ",\"attachment_only\":" << (preset.attachment_only ? "true" : "false");
    out << ",\"fallback_document\":"; text(out, preset.fallback_document ? *preset.fallback_document : std::string{});
    out << ",\"source_bindings\":[";
    for (std::size_t b = 0; b < preset.source_bindings.size(); ++b) {
      if (b) out << ',';
      out << '['; text(out, preset.source_bindings[b].first.text()); out << ','; text(out, preset.source_bindings[b].second.text()); out << ']';
    }
    out << ']';
    out << ",\"controls\":"; ids(out, preset.controls); out << ",\"groups\":"; ids(out, preset.groups);
    out << ",\"members\":"; ids(out, preset.members); out << ",\"inputs\":[";
    for (std::size_t i = 0; i < preset.inputs.size(); ++i) {
      if (i) out << ',';
      const auto& slot = preset.inputs[i];
      out << "{\"id\":"; text(out, slot.id.text()); out << ",\"name\":"; text(out, slot.name);
      out << ",\"owned\":" << (slot.owned ? "true" : "false") << ",\"required\":" << (slot.required ? "true" : "false")
          << ",\"collection\":" << (slot.collection ? "true" : "false") << ",\"parent\":";
      text(out, slot.parent ? slot.parent->text() : std::string{});
      out << ",\"defaults\":"; ids(out, slot.defaults);
      out << ",\"objects\":"; ids(out, slot.objects); out << ",\"accepted_kinds\":[";
      for (std::size_t k = 0; k < slot.accepted_kinds.size(); ++k) { if (k) out << ','; text(out, slot.accepted_kinds[k]); }
      out << "],\"attachments\":[";
      for (std::size_t a = 0; a < slot.attachments.size(); ++a) {
        if (a) out << ',';
        const auto& attachment = slot.attachments[a];
        out << "{\"object\":"; text(out, attachment.object.text());
        out << ",\"children\":"; ids(out, attachment.children);
        out << ",\"style_tags\":"; ids(out, attachment.style_tags);
        out << ",\"graphs\":"; ids(out, attachment.graphs); out << '}';
      }
      out << "]}";
    }
    out << "]}";
  }
  out << ']';
}
bool decode_preset_inputs(const Json* json, std::vector<PresetPlacement>& presets) {
  if (!json) return true;
  if (json->kind != Json::Kind::array || json->array.size() > 100000) return false;
  std::unordered_set<Uuid> unique;
  for (const auto& p : json->array) {
    PresetPlacement preset;
    if (!id(p, "id", preset.id) || !unique.insert(preset.id).second || !string(p, "name", preset.name) ||
        !read_ids(p, "members", preset.members) || !flag(p, "attachment_only", preset.attachment_only) ||
        !read_ids(p, "controls", preset.controls) || !read_ids(p, "groups", preset.groups)) return false;
    const auto* fallback = p.member("fallback_document"); const auto* bindings = p.member("source_bindings");
    if (!fallback || fallback->kind != Json::Kind::string || fallback->string.size() > (64U << 20) ||
        !bindings || bindings->kind != Json::Kind::array || bindings->array.size() > 100000) return false;
    if (!fallback->string.empty()) preset.fallback_document = std::make_shared<const std::string>(fallback->string);
    for (const auto& b : bindings->array) {
      if (b.kind != Json::Kind::array || b.array.size() != 2 || b.array[0].kind != Json::Kind::string ||
          b.array[1].kind != Json::Kind::string || !is_uuid_v7(b.array[0].string) || !is_uuid_v7(b.array[1].string)) return false;
      preset.source_bindings.emplace_back(Uuid{b.array[0].string}, Uuid{b.array[1].string});
    }
    const auto* inputs = p.member("inputs");
    if (!inputs || inputs->kind != Json::Kind::array || inputs->array.size() > 100000) return false;
    std::unordered_set<Uuid> slots;
    for (const auto& s : inputs->array) {
      PresetInputSlot slot; std::string parent;
      if (!id(s, "id", slot.id) || !slots.insert(slot.id).second || !string(s, "name", slot.name) ||
          !flag(s, "owned", slot.owned) || !flag(s, "required", slot.required) || !flag(s, "collection", slot.collection) ||
          !string(s, "parent", parent) || !read_ids(s, "objects", slot.objects) || !read_ids(s, "defaults", slot.defaults)) return false;
      if (!parent.empty()) { if (!is_uuid_v7(parent)) return false; slot.parent = Uuid{parent}; }
      const auto* kinds = s.member("accepted_kinds"); const auto* attachments = s.member("attachments");
      if (!kinds || kinds->kind != Json::Kind::array || kinds->array.size() > 256 || !attachments ||
          attachments->kind != Json::Kind::array || attachments->array.size() > 100000) return false;
      for (const auto& k : kinds->array) {
        if (k.kind != Json::Kind::string || k.string.empty() || k.string.size() > 128) return false;
        slot.accepted_kinds.push_back(k.string);
      }
      for (const auto& a : attachments->array) {
        PresetInputAttachments attachment;
        if (!id(a, "object", attachment.object) || !read_ids(a, "children", attachment.children) ||
            !read_ids(a, "style_tags", attachment.style_tags) || !read_ids(a, "graphs", attachment.graphs)) return false;
        slot.attachments.push_back(std::move(attachment));
      }
      preset.inputs.push_back(std::move(slot));
    }
    presets.push_back(std::move(preset));
  }
  return true;
}
}
