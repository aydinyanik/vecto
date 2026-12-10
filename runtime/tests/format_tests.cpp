// Round trip between the JSON and binary forms, and rejection of truncated, corrupt
// and invalid files.

#include "check.hpp"
#include "vecto_runtime/character.hpp"
#include "vecto_runtime_tools/character_data.hpp"

#include <cstring>
#include <string>
#include <vector>

namespace {

using namespace vecto_runtime;
using tools::CharacterData;

std::uint32_t read_u32(const std::vector<std::uint8_t>& bytes, std::size_t at) {
  std::uint32_t value;
  std::memcpy(&value, bytes.data() + at, sizeof(value));
  return value;
}

void write_u32(std::vector<std::uint8_t>& bytes, std::size_t at, std::uint32_t value) {
  std::memcpy(bytes.data() + at, &value, sizeof(value));
}

LoadError load_error(const std::vector<std::uint8_t>& bytes) {
  Character character;
  return Character::load(bytes, character).error;
}

void round_trip(const std::string& sample_text, std::vector<std::uint8_t>& binary) {
  CharacterData data;
  std::string error;
  VR_CHECK(tools::read_json(sample_text, data, error));
  binary = tools::encode_binary(data);

  Character character;
  const LoadStatus status = Character::load(binary, character);
  VR_CHECK(status.ok());
  if (!status.ok()) {
    std::fprintf(stderr, "load: %s\n", status.message.c_str());
    return;
  }
  // JSON -> binary -> JSON gives the same text.
  const std::string text = tools::write_json(tools::decode_character(character));
  VR_CHECK(text == sample_text);
  // binary -> JSON -> binary gives the same bytes.
  CharacterData again;
  VR_CHECK(tools::read_json(text, again, error));
  VR_CHECK(tools::encode_binary(again) == binary);
  VR_CHECK(tools::encode_binary(tools::decode_character(character)) == binary);

  VR_CHECK(character.node_count() == 4);
  VR_CHECK(character.find_node("arm") == 2);
  VR_CHECK(character.find_action("idle") == 1);
  VR_CHECK(character.required_features() ==
           (feature::region_attachments | feature::bezier_keys | feature::slot_tracks));
  VR_CHECK(character.optional_features() == feature::events);
}

void truncation(const std::vector<std::uint8_t>& binary) {
  for (std::size_t length = 0; length < binary.size(); ++length) {
    const std::vector<std::uint8_t> cut(binary.begin(), binary.begin() + static_cast<std::ptrdiff_t>(length));
    if (load_error(cut) != LoadError::truncated) {
      vecto_runtime::test::report_failure(__FILE__, __LINE__,
                                          "a file cut to " + std::to_string(length) + " bytes is not rejected as truncated");
    }
  }
}

void corruption(const std::vector<std::uint8_t>& binary) {
  for (std::size_t at = 0; at < binary.size(); ++at) {
    // optional_features (bytes 16 to 23) may carry bits a runtime does not know.
    if (at >= 16 && at < 24) {
      continue;
    }
    std::vector<std::uint8_t> damaged = binary;
    damaged[at] ^= 0x5A;
    if (load_error(damaged) == LoadError::none) {
      vecto_runtime::test::report_failure(__FILE__, __LINE__,
                                          "a file with byte " + std::to_string(at) + " changed is accepted");
    }
  }
  // A trailing byte is rejected.
  std::vector<std::uint8_t> longer = binary;
  longer.push_back(0);
  VR_CHECK(load_error(longer) == LoadError::corrupt);
}

void header_rules(const std::vector<std::uint8_t>& binary) {
  std::vector<std::uint8_t> bytes = binary;
  bytes[0] = 'X';
  VR_CHECK(load_error(bytes) == LoadError::bad_magic);

  bytes = binary;
  bytes[6] = 2;  // minor 2
  VR_CHECK(load_error(bytes) == LoadError::unsupported_version);

  bytes = binary;
  bytes[8 + 5] |= 0x01;  // required feature bit 40
  Character character;
  const LoadStatus status = Character::load(bytes, character);
  VR_CHECK(status.error == LoadError::unsupported_feature);
  VR_CHECK(status.message.find("bit 40") != std::string::npos);

  bytes = binary;
  bytes[8] &= static_cast<std::uint8_t>(~0x02u);  // drop bezier_keys although keys use it
  VR_CHECK(load_error(bytes) == LoadError::invalid_data);
}

// Inserts an unknown chunk "XTRA" after the last chunk: the loader skips it.
void unknown_chunk(const std::vector<std::uint8_t>& binary) {
  const std::uint32_t count = read_u32(binary, 24);
  const std::size_t directory_end = kHeaderSize + count * kDirectoryEntrySize;
  std::vector<std::uint8_t> bytes(binary.begin(), binary.begin() + static_cast<std::ptrdiff_t>(directory_end));
  bytes.resize(bytes.size() + kDirectoryEntrySize, 0);  // the new entry
  const std::size_t shift = kDirectoryEntrySize;        // keeps 8-byte alignment
  bytes.insert(bytes.end(), binary.begin() + static_cast<std::ptrdiff_t>(directory_end), binary.end());
  for (std::uint32_t index = 0; index < count; ++index) {
    const std::size_t entry = kHeaderSize + index * kDirectoryEntrySize;
    write_u32(bytes, entry + 8, read_u32(bytes, entry + 8) + static_cast<std::uint32_t>(shift));
  }
  const std::uint8_t payload[12] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12};
  const std::size_t offset = bytes.size();
  bytes.insert(bytes.end(), payload, payload + sizeof(payload));
  bytes.resize((bytes.size() + 7) & ~static_cast<std::size_t>(7), 0);
  const std::size_t entry = kHeaderSize + count * kDirectoryEntrySize;
  write_u32(bytes, entry, make_tag('X', 'T', 'R', 'A'));
  write_u32(bytes, entry + 8, static_cast<std::uint32_t>(offset));
  write_u32(bytes, entry + 12, sizeof(payload));
  write_u32(bytes, entry + 16, crc32(payload, sizeof(payload)));
  write_u32(bytes, 24, count + 1);
  write_u32(bytes, 28, static_cast<std::uint32_t>(bytes.size()));
  write_u32(bytes, 32, crc32(bytes.data() + kHeaderSize, (count + 1) * kDirectoryEntrySize));

  Character character;
  const LoadStatus status = Character::load(bytes, character);
  VR_CHECK(status.ok());
  VR_CHECK(character.node_count() == 4);
}

void invalid_records(const std::string& sample_text) {
  CharacterData data;
  std::string error;
  VR_CHECK(tools::read_json(sample_text, data, error));

  CharacterData forward = data;
  forward.nodes[1].parent = 3;  // parent stored after the node
  VR_CHECK(load_error(tools::encode_binary(forward)) == LoadError::invalid_data);

  CharacterData unsorted = data;
  unsorted.keys[1].frame = 30;  // beyond the action's duration
  VR_CHECK(load_error(tools::encode_binary(unsorted)) == LoadError::invalid_data);

  CharacterData duplicate = data;
  duplicate.slots[1].name = duplicate.slots[0].name;
  VR_CHECK(load_error(tools::encode_binary(duplicate)) == LoadError::invalid_data);

  CharacterData outside = data;
  outside.regions[0].x = 60;  // 60 + 16 > page width 64
  VR_CHECK(load_error(tools::encode_binary(outside)) == LoadError::invalid_data);

  // JSON-level errors name the line.
  CharacterData unused;
  std::string message;
  VR_CHECK(!tools::read_json("{\"info\": 1}", unused, message));
  VR_CHECK(!message.empty());
  std::string unknown = sample_text;
  unknown.replace(unknown.find("\"source_hash\""), 13, "\"source_hashx\"");
  VR_CHECK(!tools::read_json(unknown, unused, message));
  VR_CHECK(message.find("source_hash") != std::string::npos);
}

}  // namespace

int main(int argc, char** argv) {
  if (argc != 2) {
    std::fprintf(stderr, "usage: vecto_runtime_format_tests <samples directory>\n");
    return 2;
  }
  const std::string sample = vecto_runtime::test::read_text(std::string(argv[1]) + "/cutout_minimal.vchar.json");
  VR_CHECK(!sample.empty());
  std::vector<std::uint8_t> binary;
  round_trip(sample, binary);
  if (!binary.empty()) {
    truncation(binary);
    corruption(binary);
    header_rules(binary);
    unknown_chunk(binary);
  }
  invalid_records(sample);
  return vecto_runtime::test::finish("format");
}
