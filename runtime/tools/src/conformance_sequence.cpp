// GAME-033: the sequence members of a conformance reference and the comparison of the
// frame each sequence slot shows (vecto_runtime_tools/conformance.hpp).

#include "conformance_sequence.hpp"

#include <charconv>
#include <system_error>
#include <unordered_map>

namespace vecto_runtime::tools::sequence_reference {

namespace {

std::string where(const json::Value& value) {
  return "line " + std::to_string(value.line) + ", column " + std::to_string(value.column);
}

std::string quoted(std::string_view text) {
  std::string out = "\"";
  for (const char c : text) {
    if (c == '"' || c == '\\') {
      out += '\\';
    }
    out += c;
  }
  return out + "\"";
}

std::string frame_text(const std::optional<std::uint32_t>& frame) {
  return frame ? std::to_string(*frame) : std::string("null");
}

}  // namespace

bool read_sequence_slots(const json::Value* value, std::vector<std::string>& out, std::string& error) {
  if (value == nullptr) {
    return true;
  }
  if (value->type != json::Type::array) {
    error = where(*value) + ": \"sequence_slots\" must be an array of ids";
    return false;
  }
  for (const auto& item : value->items) {
    if (item.type != json::Type::string) {
      error = where(item) + ": an id string is expected";
      return false;
    }
    out.push_back(item.text);
  }
  return true;
}

bool read_cels(const json::Value* value, ReferencePose& pose, std::string& error) {
  if (value == nullptr) {
    return true;
  }
  if (value->type != json::Type::array) {
    error = where(*value) + ": \"cels\" must be an array";
    return false;
  }
  for (const auto& item : value->items) {
    if (item.type == json::Type::null) {
      pose.cels.emplace_back();
      continue;
    }
    std::uint32_t frame = 0;
    const char* begin = item.text.data();
    const char* end = begin + item.text.size();
    const auto parsed = std::from_chars(begin, end, frame);
    if (item.type != json::Type::number || parsed.ec != std::errc() || parsed.ptr != end) {
      error = where(item) + ": a cel is a frame index or null";
      return false;
    }
    pose.cels.emplace_back(frame);
  }
  return true;
}

std::string sequence_slots_text(const Reference& reference) {
  if (reference.sequence_slots.empty()) {
    return {};
  }
  std::string out = "  \"sequence_slots\": [";
  for (std::size_t index = 0; index < reference.sequence_slots.size(); ++index) {
    out += (index > 0 ? ", " : "") + quoted(reference.sequence_slots[index]);
  }
  return out + "],\n";
}

std::string cels_text(const Reference& reference, const ReferencePose& pose) {
  if (reference.sequence_slots.empty()) {
    return {};
  }
  std::string out = ",\n     \"cels\": [";
  for (std::size_t index = 0; index < pose.cels.size(); ++index) {
    out += (index > 0 ? ", " : "") + frame_text(pose.cels[index]);
  }
  return out + "]";
}

bool resolve_slots(const Reference& reference, const Character& character, std::vector<std::uint32_t>& slots,
                   std::string& error) {
  std::unordered_map<std::string_view, std::uint32_t> index;
  for (std::uint32_t slot = 0; slot < character.slot_count(); ++slot) {
    index.emplace(character.string(character.slot(slot).id), slot);
  }
  for (const auto& id : reference.sequence_slots) {
    const auto found = index.find(id);
    if (found == index.end()) {
      error = "the character has no slot with id " + id;
      return false;
    }
    slots.push_back(found->second);
  }
  for (const auto& pose : reference.poses) {
    if (pose.cels.size() != slots.size()) {
      error = "a pose has " + std::to_string(pose.cels.size()) + " cel entries; the reference lists " +
              std::to_string(slots.size()) + " sequence slots";
      return false;
    }
  }
  return true;
}

void compare_cels(const Character& character, const Instance& instance, std::span<const std::uint32_t> slots,
                  const ReferencePose& expected, const std::string& pose, ConformResult& result) {
  for (std::size_t row = 0; row < slots.size(); ++row) {
    const std::uint32_t shown = instance.sequence_frame(slots[row]);
    const std::optional<std::uint32_t> actual =
        shown == kNone ? std::nullopt : std::optional<std::uint32_t>(shown);
    ++result.values;
    if (actual == expected.cels[row]) {
      continue;
    }
    if (result.failures++ == 0) {
      result.first_failure = pose + ": " + std::string(character.string(character.slot(slots[row]).name)) +
                             " shows cel " + frame_text(actual) + "; the reference shows cel " +
                             frame_text(expected.cels[row]);
    }
  }
}

}  // namespace vecto_runtime::tools::sequence_reference
