// GAME-044: atlas Sizes (runtime/spec/format.md section 21). The Vecto export with 1x and 2x
// pages (runtime/samples/atlas_sizes.vchar.json) loads with two Sizes and optional feature bit
// 19; the Size picked for a ratio; the pose is the same whichever Size an engine draws; a file
// whose second Size is not the main layout scaled is rejected; a one-Size file has one Size.

#include "check.hpp"
#include "vecto_runtime/atlas_variants.hpp"
#include "vecto_runtime/format.hpp"
#include "vecto_runtime/instance.hpp"
#include "vecto_runtime_tools/character_data.hpp"

#include <cstdio>
#include <string>
#include <vector>

namespace {

using namespace vecto_runtime;

bool load(const std::string& path, tools::CharacterData& data, std::vector<std::uint8_t>& bytes,
          Character& character) {
  std::string error;
  if (!tools::read_json(test::read_text(path), data, error)) {
    std::fprintf(stderr, "%s: %s\n", path.c_str(), error.c_str());
    return false;
  }
  bytes = tools::encode_binary(data);
  const LoadStatus status = Character::load(bytes, character);
  if (!status.ok()) {
    std::fprintf(stderr, "%s: %s\n", path.c_str(), status.message.c_str());
  }
  return status.ok();
}

void check_sizes(const std::string& directory) {
  tools::CharacterData data;
  std::vector<std::uint8_t> bytes;
  Character character;
  if (!load(directory + "/atlas_sizes.vchar.json", data, bytes, character)) {
    VR_CHECK(false);
    return;
  }
  VR_CHECK((character.optional_features() & feature::atlas_variants) != 0);
  VR_CHECK(atlas_size_count(character) == 2);
  VR_CHECK(atlas_size_page_count(character) == 1);
  VR_CHECK(atlas_size_ratio(character, 0) == 1.0);
  VR_CHECK(atlas_size_ratio(character, 1) == 2.0);
  VR_CHECK(atlas_size_page(character, 1, 0) == 1);
  VR_CHECK(pick_atlas_size(character, 1.0) == 0);
  VR_CHECK(pick_atlas_size(character, 2.0) == 1);
  VR_CHECK(pick_atlas_size(character, 0.5) == 0);
  VR_CHECK(pick_atlas_size(character, 1.5) == 1);  // nearer to 2 by factors of two
  VR_CHECK(pick_atlas_size(character, 8.0) == 1);
  // Every region is on a main page; the vertices do not depend on the Size.
  Instance instance(character);
  Pose pose;
  instance.pose(pose);
  VR_CHECK(!pose.draws().empty());
  for (const DrawItem& draw : pose.draws()) {
    VR_CHECK(draw.page < atlas_size_page_count(character));
  }

  // The second Size's page one texel narrower than twice the main page: rejected.
  tools::CharacterData wrong = data;
  wrong.pages[1].width -= 1;
  std::vector<std::uint8_t> wrong_bytes = tools::encode_binary(wrong);
  Character rejected;
  const LoadStatus status = Character::load(wrong_bytes, rejected);
  VR_CHECK(!status.ok());
  VR_CHECK(status.message.find("atlas sizes") != std::string::npos);
}

void check_one_size(const std::string& directory) {
  tools::CharacterData data;
  std::vector<std::uint8_t> bytes;
  Character character;
  if (!load(directory + "/straight_alpha.vchar.json", data, bytes, character)) {
    VR_CHECK(false);
    return;
  }
  VR_CHECK((character.optional_features() & feature::atlas_variants) == 0);
  VR_CHECK(atlas_size_count(character) == 1);
  VR_CHECK(atlas_size_page_count(character) == character.page_count());
  VR_CHECK(pick_atlas_size(character, 2.0) == 0);
  VR_CHECK(character.info().alpha_mode == static_cast<std::uint32_t>(AlphaMode::straight));
}

}  // namespace

int main(int argc, char** argv) {
  if (argc != 2) {
    std::fprintf(stderr, "usage: vecto_runtime_atlas_variants_tests <samples directory>\n");
    return 2;
  }
  check_sizes(argv[1]);
  check_one_size(argv[1]);
  return vecto_runtime::test::finish("vecto_runtime_atlas_variants_tests");
}
