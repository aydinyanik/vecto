// Conformance harness (GAME-007): every shared sample in runtime/samples/ that has a
// reference conforms at the same-machine tolerance, the reference reads back to the
// same text, and a corrupted reference fails. Writes the corrupted reference of the
// first sample to the output folder for the `vchar conform` failure test.

#include "check.hpp"
#include "vecto_runtime_tools/character_data.hpp"
#include "vecto_runtime_tools/conformance.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace {

using namespace vecto_runtime;

constexpr std::string_view kSuffix = ".reference.json";

void check_sample(const std::filesystem::path& reference_path, const std::filesystem::path& output, bool first) {
  const std::string name = reference_path.filename().string();
  const std::string stem = name.substr(0, name.size() - kSuffix.size());
  const std::string text = test::read_text(reference_path.string());
  tools::Reference reference;
  std::string error;
  VR_CHECK(tools::read_reference(text, reference, error));
  if (!error.empty()) {
    std::fprintf(stderr, "%s: %s\n", name.c_str(), error.c_str());
    return;
  }
  // The written form is canonical: reading and writing it again gives the same text.
  VR_CHECK(tools::write_reference(reference) == text);
  VR_CHECK(!reference.poses.empty());

  std::vector<std::uint8_t> bytes;
  Character character;
  const auto character_path = reference_path.parent_path() / (stem + ".vchar.json");
  VR_CHECK(tools::load_any(character_path.string(), bytes, character, error));
  if (!error.empty()) {
    std::fprintf(stderr, "%s: %s\n", character_path.string().c_str(), error.c_str());
    return;
  }
  const auto passed = tools::conform(reference, character, tools::Tolerance::same_machine);
  VR_CHECK(passed.error.empty());
  VR_CHECK(passed.passed);
  VR_CHECK(passed.poses == reference.poses.size());
  if (!passed.passed) {
    std::fprintf(stderr, "%s: %s\n", name.c_str(), passed.first_failure.c_str());
  }

  // Corrupted: one corner of the last pose moves by ten times the allowed difference.
  tools::Reference corrupted = reference;
  auto& corners = corrupted.poses.back().corners;
  const auto drawn = std::find_if(corners.begin(), corners.end(), [](const auto& row) { return row.has_value(); });
  // GAME-010: a sample drawing only mesh attachments moves one render vertex instead.
  auto& meshes = corrupted.poses.back().vertices;
  const auto mesh = std::find_if(meshes.begin(), meshes.end(), [](const auto& row) { return row.has_value(); });
  VR_CHECK(drawn != corners.end() || mesh != meshes.end());
  if (drawn != corners.end() || mesh != meshes.end()) {
    if (drawn != corners.end()) {
      (**drawn)[0] += passed.position_limit * 10;
    } else {
      // GAME-013: a corrected mesh (export mode corrections) is allowed its stated drift, so
      // the vertex moves twice that much further (its own drift is at most the stated one).
      double stated = 0;
      if (character.info().export_mode == static_cast<std::uint32_t>(ExportMode::corrections)) {
        for (std::uint32_t index = 0; index < character.corrected_mesh_count(); ++index) {
          stated = std::max(stated, static_cast<double>(character.corrected_mesh(index).drift_max));
        }
      }
      (**mesh)[0] += passed.position_limit * 10 + 2 * stated;
    }
    const auto failed = tools::conform(corrupted, character, tools::Tolerance::same_machine);
    VR_CHECK(failed.error.empty());
    VR_CHECK(!failed.passed);
    VR_CHECK(failed.failures == 1);
    // GAME-013: a corrected vertex is measured as drift.
    VR_CHECK(std::max(failed.largest, failed.largest_drift) >= passed.position_limit * 9);
    if (first) {
      std::ofstream file(output / "corrupted.reference.json", std::ios::binary | std::ios::trunc);
      file << tools::write_reference(corrupted);
      VR_CHECK(static_cast<bool>(file.flush()));
      std::filesystem::copy_file(character_path, output / "corrupted.vchar.json",
                                 std::filesystem::copy_options::overwrite_existing);
    }
  }

  // A reference naming a node the character lacks is an error, not a pass.
  tools::Reference unknown = reference;
  unknown.nodes.front() = "not-a-node";
  VR_CHECK(!tools::conform(unknown, character, tools::Tolerance::same_machine).error.empty());
}

}  // namespace

int main(int argc, char** argv) {
  if (argc < 3) {
    std::fprintf(stderr, "usage: vecto_runtime_conformance_tests <samples folder> <output folder>\n");
    return 2;
  }
  const std::filesystem::path samples(argv[1]);
  const std::filesystem::path output(argv[2]);
  std::filesystem::create_directories(output);
  std::vector<std::filesystem::path> references;
  for (const auto& entry : std::filesystem::directory_iterator(samples)) {
    const std::string name = entry.path().filename().string();
    if (name.size() > kSuffix.size() && name.ends_with(kSuffix)) {
      references.push_back(entry.path());
    }
  }
  std::sort(references.begin(), references.end());
  VR_CHECK(!references.empty());
  for (std::size_t index = 0; index < references.size(); ++index) {
    check_sample(references[index], output, index == 0);
  }
  return test::finish("conformance");
}
