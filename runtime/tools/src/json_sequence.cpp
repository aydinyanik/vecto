// GAME-033: the frames of a sequence attachment in the JSON form.
//
//   "setup_frame": index or null              frame shown at rest; null: nothing at rest
//   "frames":      [{"region": id or null, "x": x, "y": y}, ...]
//                                             one object per line; a null region draws nothing

#include "json_sequence.hpp"

#include "vecto_runtime_tools/number_text.hpp"

#include <charconv>
#include <system_error>

namespace vecto_runtime::tools::sequence_json {

namespace {

using json::Type;
using json::Value;

bool fail(Problem& problem, const Value& at, std::string message) {
  problem.at = &at;
  problem.message = std::move(message);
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

bool parse_number(const Value& value, const std::string& where, float& out, Problem& problem) {
  if (value.type != Type::number) {
    return fail(problem, value, where + " must be a number");
  }
  const char* begin = value.text.data();
  const char* end = begin + value.text.size();
  const auto result = parse_decimal(begin, end, out);
  if (result.ec != std::errc() || result.ptr != end) {
    return fail(problem, value, where + " is out of the 32-bit float range");
  }
  return true;
}

bool parse_index(const Value& value, const std::string& where, std::uint32_t& out, Problem& problem) {
  if (value.type != Type::number || value.text.find_first_of(".eE") != std::string::npos) {
    return fail(problem, value, where + " must be an integer");
  }
  const char* begin = value.text.data();
  const char* end = begin + value.text.size();
  const auto result = std::from_chars(begin, end, out);
  if (result.ec != std::errc() || result.ptr != end) {
    return fail(problem, value, where + " is out of range");
  }
  return true;
}

bool read_frame(const Value& value, const std::unordered_map<std::string, std::uint32_t>& region_ids,
                const std::string& where, SequenceFrameRecord& out, Problem& problem) {
  if (value.type != Type::object) {
    return fail(problem, value, where + " must be an object");
  }
  for (const auto& [name, item] : value.members) {
    if (name != "region" && name != "x" && name != "y") {
      return fail(problem, item, where + ": unknown member '" + name + "'");
    }
  }
  const Value* region = member(value, "region");
  const Value* x = member(value, "x");
  const Value* y = member(value, "y");
  if (region == nullptr || x == nullptr || y == nullptr || value.members.size() != 3) {
    return fail(problem, value, where + " needs exactly 'region', 'x' and 'y'");
  }
  if (region->type == Type::null) {
    out.region = kNone;
  } else if (region->type != Type::string) {
    return fail(problem, *region, where + ".region must be an id or null");
  } else {
    const auto found = region_ids.find(region->text);
    if (found == region_ids.end()) {
      return fail(problem, *region, where + ".region: no element has the id '" + region->text + "'");
    }
    out.region = found->second;
  }
  return parse_number(*x, where + ".x", out.x, problem) && parse_number(*y, where + ".y", out.y, problem);
}

std::string number(float value) {
  char buffer[32];
  const auto result = std::to_chars(buffer, buffer + sizeof(buffer), value);
  return std::string(buffer, result.ptr);
}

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

bool read_sequence(const Value& setup_frame, const Value& frames,
                   const std::unordered_map<std::string, std::uint32_t>& region_ids, const std::string& where,
                   SequenceRecord sequence, CharacterData& out, Problem& problem) {
  if (setup_frame.type == Type::null) {
    sequence.setup_frame = kNone;
  } else if (!parse_index(setup_frame, where + ".setup_frame", sequence.setup_frame, problem)) {
    return false;
  }
  if (frames.type != Type::array) {
    return fail(problem, frames, where + ".frames must be an array");
  }
  sequence.first_frame = static_cast<std::uint32_t>(out.sequence_frames.size());
  sequence.frame_count = static_cast<std::uint32_t>(frames.items.size());
  for (std::size_t index = 0; index < frames.items.size(); ++index) {
    SequenceFrameRecord frame{};
    if (!read_frame(frames.items[index], region_ids, where + ".frames[" + std::to_string(index) + "]", frame,
                    problem)) {
      return false;
    }
    out.sequence_frames.push_back(frame);
  }
  out.sequences.push_back(sequence);
  return true;
}

std::vector<std::pair<std::string_view, std::string>> write_sequence_members(const CharacterData& data,
                                                                             std::uint32_t sequence, int depth) {
  const SequenceRecord& record = data.sequences.at(sequence);
  std::string frames = "[]";
  if (record.frame_count > 0) {
    frames = "[\n";
    for (std::uint32_t index = 0; index < record.frame_count; ++index) {
      const SequenceFrameRecord& frame = data.sequence_frames.at(record.first_frame + index);
      const std::string region =
          frame.region == kNone ? std::string("null") : quoted(data.text(data.regions.at(frame.region).id));
      frames += padding(depth + 1) + "{\"region\": " + region + ", \"x\": " + number(frame.x) +
                ", \"y\": " + number(frame.y) + "}";
      frames += index + 1 < record.frame_count ? ",\n" : "\n";
    }
    frames += padding(depth) + "]";
  }
  const std::string setup = record.setup_frame == kNone ? std::string("null") : std::to_string(record.setup_frame);
  return {{"setup_frame", setup}, {"frames", frames}};
}

}  // namespace vecto_runtime::tools::sequence_json
