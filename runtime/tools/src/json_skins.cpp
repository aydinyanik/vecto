// GAME-032: skins in the JSON form.
//
//   "skins": {
//     "list": [{"id": id, "name": name, "setup": bool,
//               "slots": [{"slot": slot id, "frame": index or null}, ...]}, ...],
//     "frame_names": [{"attachment": sequence attachment id, "names": [name, ...]}, ...]
//   }
//
// "frame_names" lists every sequence attachment once, in attachment order, with one name per
// frame; it may be left out (the file then names no frame, and set_attachment cannot be used).

#include "json_skins.hpp"

#include <charconv>
#include <system_error>
#include <vector>

namespace vecto_runtime::tools::skins_json {

namespace {

using json::Type;
using json::Value;

struct Reader {
  const std::unordered_map<std::string, std::uint32_t>& slot_ids;
  const std::unordered_map<std::string, std::uint32_t>& attachment_ids;
  CharacterData& out;
  const Value*& at;
  std::string& message;

  bool fail(const Value& value, std::string text) {
    at = &value;
    message = std::move(text);
    return false;
  }

  const Value* member(const Value& object, std::string_view key) {
    for (const auto& [name, value] : object.members) {
      if (name == key) {
        return &value;
      }
    }
    return nullptr;
  }

  bool only(const Value& object, const std::string& where, std::initializer_list<std::string_view> keys) {
    if (object.type != Type::object) {
      return fail(object, where + " must be an object");
    }
    for (const auto& [name, value] : object.members) {
      bool known = false;
      for (const auto key : keys) {
        known = known || name == key;
      }
      if (!known) {
        return fail(value, where + ": unknown member '" + name + "'");
      }
    }
    return true;
  }

  bool text(const Value* value, const Value& owner, const std::string& where, std::string& result) {
    if (value == nullptr || value->type != Type::string || value->text.empty()) {
      return fail(value != nullptr ? *value : owner, where + " must be a string that is not empty");
    }
    result = value->text;
    return true;
  }

  bool index(const Value& value, const std::string& where, std::uint32_t& result) {
    if (value.type != Type::number || value.text.find_first_of(".eE-") != std::string::npos) {
      return fail(value, where + " must be a whole number of at least 0");
    }
    const char* begin = value.text.data();
    const char* end = begin + value.text.size();
    const auto parsed = std::from_chars(begin, end, result);
    if (parsed.ec != std::errc() || parsed.ptr != end) {
      return fail(value, where + " is out of range");
    }
    return true;
  }

  bool skin(const Value& value, const std::string& where) {
    if (!only(value, where, {"id", "name", "setup", "slots"})) {
      return false;
    }
    std::string id;
    std::string name;
    if (!text(member(value, "id"), value, where + ".id", id) || !text(member(value, "name"), value, where + ".name", name)) {
      return false;
    }
    const Value* setup = member(value, "setup");
    if (setup == nullptr || setup->type != Type::boolean) {
      return fail(setup != nullptr ? *setup : value, where + ".setup must be true or false");
    }
    const Value* slots = member(value, "slots");
    if (slots == nullptr || slots->type != Type::array) {
      return fail(slots != nullptr ? *slots : value, where + ".slots must be an array");
    }
    SkinSetRecord record{};
    record.id = out.intern(id);
    record.name = out.intern(name);
    record.setup = setup->boolean ? 1 : 0;
    record.first_entry = static_cast<std::uint32_t>(out.skin_entries.size());
    record.entry_count = static_cast<std::uint32_t>(slots->items.size());
    for (std::size_t item = 0; item < slots->items.size(); ++item) {
      const Value& entry = slots->items[item];
      const std::string at_entry = where + ".slots[" + std::to_string(item) + "]";
      if (!only(entry, at_entry, {"slot", "frame"})) {
        return false;
      }
      const Value* slot = member(entry, "slot");
      const Value* frame = member(entry, "frame");
      if (slot == nullptr || slot->type != Type::string || frame == nullptr) {
        return fail(entry, at_entry + " needs 'slot' (an id) and 'frame' (an index or null)");
      }
      const auto found = slot_ids.find(slot->text);
      if (found == slot_ids.end()) {
        return fail(*slot, at_entry + ".slot: no slot has the id '" + slot->text + "'");
      }
      SkinEntryRecord shown{found->second, kNone};
      if (frame->type != Type::null && !index(*frame, at_entry + ".frame", shown.frame)) {
        return false;
      }
      out.skin_entries.push_back(shown);
    }
    out.skin_sets.push_back(record);
    return true;
  }

  // One name per frame of every sequence attachment, in attachment order.
  bool frame_names(const Value& list) {
    if (list.type != Type::array) {
      return fail(list, "skins.frame_names must be an array");
    }
    std::vector<std::uint32_t> names(out.sequence_frames.size(), kNone);
    std::vector<bool> seen(out.sequences.size(), false);
    for (std::size_t item = 0; item < list.items.size(); ++item) {
      const Value& value = list.items[item];
      const std::string where = "skins.frame_names[" + std::to_string(item) + "]";
      if (!only(value, where, {"attachment", "names"})) {
        return false;
      }
      const Value* attachment = member(value, "attachment");
      const Value* frames = member(value, "names");
      if (attachment == nullptr || attachment->type != Type::string || frames == nullptr ||
          frames->type != Type::array) {
        return fail(value, where + " needs 'attachment' (an id) and 'names' (an array)");
      }
      const auto found = attachment_ids.find(attachment->text);
      if (found == attachment_ids.end() ||
          out.attachments.at(found->second).kind != static_cast<std::uint32_t>(AttachmentKind::sequence)) {
        return fail(*attachment, where + ".attachment must name a sequence attachment");
      }
      const std::uint32_t sequence = out.attachments.at(found->second).data;
      const SequenceRecord& record = out.sequences.at(sequence);
      if (seen[sequence] || frames->items.size() != record.frame_count) {
        return fail(*frames, where + ".names must name each frame of the attachment once");
      }
      seen[sequence] = true;
      for (std::uint32_t frame = 0; frame < record.frame_count; ++frame) {
        std::string name;
        if (!text(&frames->items[frame], *frames, where + ".names[" + std::to_string(frame) + "]", name)) {
          return false;
        }
        names[record.first_frame + frame] = out.intern(name);
      }
    }
    for (const bool named : seen) {
      if (!named) {
        return fail(list, "skins.frame_names must list every sequence attachment");
      }
    }
    out.frame_names = std::move(names);
    return true;
  }
};

std::string quoted(std::string_view text) {
  static constexpr char kHex[] = "0123456789abcdef";
  std::string out = "\"";
  for (const char character : text) {
    const auto byte = static_cast<unsigned char>(character);
    if (character == '"' || character == '\\') {
      out += '\\';
      out += character;
    } else if (character == '\n') {
      out += "\\n";
    } else if (character == '\r') {
      out += "\\r";
    } else if (character == '\t') {
      out += "\\t";
    } else if (byte < 0x20) {
      out += "\\u00";
      out += kHex[byte >> 4];
      out += kHex[byte & 0x0F];
    } else {
      out += character;
    }
  }
  out += '"';
  return out;
}

std::string padding(int depth) {
  return std::string(static_cast<std::size_t>(depth) * 2, ' ');
}

}  // namespace

bool read_skins(const Value& skins, const std::unordered_map<std::string, std::uint32_t>& slot_ids,
                const std::unordered_map<std::string, std::uint32_t>& attachment_ids, CharacterData& out,
                const Value*& at, std::string& message) {
  Reader reader{slot_ids, attachment_ids, out, at, message};
  if (!reader.only(skins, "skins", {"list", "frame_names"})) {
    return false;
  }
  const Value* list = reader.member(skins, "list");
  if (list == nullptr || list->type != Type::array) {
    return reader.fail(list != nullptr ? *list : skins, "skins.list must be an array");
  }
  for (std::size_t item = 0; item < list->items.size(); ++item) {
    if (!reader.skin(list->items[item], "skins.list[" + std::to_string(item) + "]")) {
      return false;
    }
  }
  const Value* names = reader.member(skins, "frame_names");
  return names == nullptr || reader.frame_names(*names);
}

std::string write_skins(const CharacterData& data, int depth) {
  const std::string inner = padding(depth + 1);
  const std::string item = padding(depth + 2);
  std::string out = "{\n" + inner + "\"list\": [\n";
  for (std::size_t index = 0; index < data.skin_sets.size(); ++index) {
    const SkinSetRecord& skin = data.skin_sets[index];
    out += item + "{\"id\": " + quoted(data.text(skin.id)) + ", \"name\": " + quoted(data.text(skin.name)) +
           ", \"setup\": " + (skin.setup != 0 ? "true" : "false") + ", \"slots\": [";
    for (std::uint32_t entry = 0; entry < skin.entry_count; ++entry) {
      const SkinEntryRecord& shown = data.skin_entries.at(skin.first_entry + entry);
      out += entry == 0 ? "" : ", ";
      out += "{\"slot\": " + quoted(data.text(data.slots.at(shown.slot).id)) + ", \"frame\": " +
             (shown.frame == kNone ? std::string("null") : std::to_string(shown.frame)) + "}";
    }
    out += std::string("]}") + (index + 1 < data.skin_sets.size() ? "," : "") + "\n";
  }
  out += inner + "]";
  if (!data.frame_names.empty()) {
    out += ",\n" + inner + "\"frame_names\": [\n";
    bool first = true;
    for (const AttachmentRecord& attachment : data.attachments) {
      if (attachment.kind != static_cast<std::uint32_t>(AttachmentKind::sequence)) {
        continue;
      }
      const SequenceRecord& sequence = data.sequences.at(attachment.data);
      out += first ? "" : ",\n";
      first = false;
      out += item + "{\"attachment\": " + quoted(data.text(attachment.id)) + ", \"names\": [";
      for (std::uint32_t frame = 0; frame < sequence.frame_count; ++frame) {
        out += frame == 0 ? "" : ", ";
        out += quoted(data.text(data.frame_names.at(sequence.first_frame + frame)));
      }
      out += "]}";
    }
    out += "\n" + inner + "]";
  }
  return out + "\n" + padding(depth) + "}";
}

}  // namespace vecto_runtime::tools::skins_json
