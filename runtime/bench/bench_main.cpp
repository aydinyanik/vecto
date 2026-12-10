// GAME-061: the core benchmark. It measures the rows of section 8 of
// docs/plans/game-character-runtime.md as closely as the samples allow, single thread, and
// prints the median time per frame with its spread, as text and optionally as JSON. Every
// row that produces results also prints a checksum of every result buffer (world
// transforms, vertices, indices, draw items) over a fixed sequence of poses, so a build
// that changes any result bit shows a different checksum.
//
//   vecto_runtime_bench <samples directory> [--quick] [--runs N] [--json <file>]
//
// --quick runs few repetitions (CI); timings are then rough, checksums are the same.

#include "bench.hpp"
#include "synthetic.hpp"

#include "vecto_runtime/character.hpp"
#include "vecto_runtime_tools/character_data.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

#if defined(_MSC_VER)
#include <intrin.h>
#elif defined(__x86_64__) || defined(__i386__)
#include <cpuid.h>
#endif

namespace {

// Heap bytes in use (the memory report below): each block carries its size in a 16-byte
// header, so freeing subtracts it. The benchmark is single-threaded.
std::size_t allocated_bytes = 0;
constexpr std::size_t kHeader = 16;

void* counted(std::size_t size) {
  auto* block = static_cast<unsigned char*>(std::malloc(size + kHeader));
  if (block == nullptr) {
    std::abort();
  }
  std::memcpy(block, &size, sizeof(size));
  allocated_bytes += size;
  return block + kHeader;
}

void released(void* memory) noexcept {
  if (memory == nullptr) {
    return;
  }
  auto* block = static_cast<unsigned char*>(memory) - kHeader;
  std::size_t size = 0;
  std::memcpy(&size, block, sizeof(size));
  allocated_bytes -= size;
  std::free(block);
}

}  // namespace

void* operator new(std::size_t size) {
  return counted(size);
}

void* operator new[](std::size_t size) {
  return counted(size);
}

void operator delete(void* memory) noexcept {
  released(memory);
}

void operator delete[](void* memory) noexcept {
  released(memory);
}

void operator delete(void* memory, std::size_t) noexcept {
  released(memory);
}

void operator delete[](void* memory, std::size_t) noexcept {
  released(memory);
}

namespace vecto_runtime::bench {

namespace {

// Fixed rule (c) of section 8: the file bytes and what a loaded Character allocates (with its
// Live Mesh factors prepared) are shared; an Instance and its Pose are per character on screen.
// A second Instance of the same Character must allocate no factor: it costs what the first does.
void memory_report(const std::string& samples) {
  std::printf("\nmemory (bytes; shared = the file plus what loading and prepare_solve() allocate; instance = "
              "sizeof(Instance) plus what an Instance and its Pose allocate over 30 poses):\n");
  std::printf("  %-18s %10s %10s %10s %10s %8s\n", "sample", "file", "shared", "instance", "second", "share");
  const char* names[] = {"cutout_minimal", "ik_arm", "spring_hair", "weighted_arm", "live_arm",
                         "fold_arm",       "corrected_arm", "both_arm"};
  for (const char* name : names) {
    std::vector<std::uint8_t> bytes;
    {
      Character scratch;
      std::string error;
      if (!tools::load_any(samples + "/" + name + ".vchar.json", bytes, scratch, error)) {
        continue;
      }
    }
    const std::size_t before_load = allocated_bytes;
    Character character;
    if (Character::load(bytes, character).error != LoadError::none) {
      continue;
    }
    character.prepare_solve();
    const std::size_t shared = bytes.size() + (allocated_bytes - before_load);
    std::size_t per_instance[2] = {};
    for (std::size_t& cost : per_instance) {
      const std::size_t before = allocated_bytes;
      {
        Instance instance(character);
        Pose pose;
        instance.set_action_index(0);
        for (int frame = 0; frame < 30; ++frame) {
          instance.set_frame(frame * 0.25);
          instance.secondary_motion().advance(1.0 / 60.0);
          instance.pose(pose);
        }
        cost = sizeof(Instance) + (allocated_bytes - before);
      }
    }
    std::printf("  %-18s %10zu %10zu %10zu %10zu %7.1f%%\n", name, bytes.size(), shared, per_instance[0],
                per_instance[1], 100.0 * static_cast<double>(per_instance[0]) / static_cast<double>(shared));
  }
}

std::string cpu_name() {
#if defined(_M_X64) || defined(__x86_64__)
  unsigned int words[12] = {};
  for (unsigned int leaf = 0; leaf < 3; ++leaf) {
#if defined(_MSC_VER)
    int registers[4] = {};
    __cpuid(registers, static_cast<int>(0x80000002u + leaf));
    std::memcpy(words + leaf * 4, registers, sizeof(registers));
#else
    __get_cpuid(0x80000002u + leaf, &words[leaf * 4], &words[leaf * 4 + 1], &words[leaf * 4 + 2],
                &words[leaf * 4 + 3]);
#endif
  }
  char text[49] = {};
  std::memcpy(text, words, 48);
  std::string name(text);
  const auto first = name.find_first_not_of(' ');
  return first == std::string::npos ? "unknown x86-64" : name.substr(first);
#else
  return "unknown (not x86-64)";
#endif
}

std::string compiler_name() {
#if defined(__clang__)
#if defined(_MSC_VER)
  return "clang-cl " __clang_version__;
#else
  return "clang " __clang_version__;
#endif
#elif defined(_MSC_VER)
  return "MSVC cl " + std::to_string(_MSC_FULL_VER);
#elif defined(__GNUC__)
  return "g++ " __VERSION__;
#else
  return "unknown";
#endif
}

struct Loaded {
  std::vector<std::uint8_t> bytes;
  std::unique_ptr<Character> character = std::make_unique<Character>();
};

bool load_sample(const std::string& path, Loaded& out) {
  std::string error;
  if (!tools::load_any(path, out.bytes, *out.character, error)) {
    std::fprintf(stderr, "%s: %s\n", path.c_str(), error.c_str());
    return false;
  }
  return true;
}

bool load_bytes(std::vector<std::uint8_t> bytes, Loaded& out, const char* what) {
  out.bytes = std::move(bytes);
  const LoadStatus status = Character::load(out.bytes, *out.character);
  if (status.error != LoadError::none) {
    std::fprintf(stderr, "%s does not load: %s\n", what, status.message.c_str());
    return false;
  }
  return true;
}

double percentile(std::vector<double> values, double share) {
  if (values.empty()) {
    return 0;
  }
  std::sort(values.begin(), values.end());
  const double at = share * static_cast<double>(values.size() - 1);
  const auto low = static_cast<std::size_t>(std::floor(at));
  const auto high = std::min(values.size() - 1, low + 1);
  return values[low] + (values[high] - values[low]) * (at - static_cast<double>(low));
}

// One playing instance per (character, offset): the action at `action_index`, 1/60 s per
// frame (a one-shot action sweeps its frames back and forth instead of holding its end),
// secondary motion stepped with it.
struct Player {
  Instance instance;
  Pose pose;
  double offset = 0;
  double duration = 0;  // action frames of a one-shot action, 0 for a looping one
  Player(const Character& character, std::uint32_t action_index, double start) : instance(character), offset(start) {
    instance.set_action_index(action_index);
    if (instance.action_index() != kNone && character.action(action_index).loop == 0) {
      duration = character.action(action_index).duration;
    }
  }
  void frame(int k) {
    const double seconds = offset + static_cast<double>(k) / 60.0;
    if (duration > 0) {
      const double frame = std::fmod(seconds * 30.0, 2.0 * duration);
      instance.set_frame(frame <= duration ? frame : 2.0 * duration - frame);
    } else {
      instance.set_time(seconds);
    }
    instance.secondary_motion().advance(1.0 / 60.0);
    instance.pose(pose);
  }
};

// A row that plays `players` together for `frames` frames: a checksum pass on fresh
// instances, then the timed runs.
Row play_row(const Settings& settings, std::string id, std::string what, std::string input, double target,
             std::vector<std::unique_ptr<Player>>& players, int frames) {
  Row row{std::move(id), std::move(what), std::move(input), target};
  Checksum checksum;
  for (int k = 0; k < frames; ++k) {
    for (auto& player : players) {
      player->frame(k);
      checksum.add(player->pose);
    }
  }
  row.checksum = checksum.value();
  row.has_checksum = true;
  row.runs_us = time_frames(settings, frames, [&](int k) {
    for (auto& player : players) {
      player->frame(k + frames);
    }
  });
  return row;
}

std::vector<std::unique_ptr<Player>> players_of(const Character& character, std::uint32_t action, int count,
                                                double spacing) {
  std::vector<std::unique_ptr<Player>> players;
  for (int index = 0; index < count; ++index) {
    players.push_back(std::make_unique<Player>(character, action, spacing * static_cast<double>(index)));
  }
  return players;
}

std::string describe(const Character& character, const std::vector<std::uint8_t>& bytes) {
  std::uint32_t tracks = 0;
  for (std::uint32_t action = 0; action < character.action_count() && action < 1; ++action) {
    tracks += character.action(action).track_count;
  }
  return std::to_string(character.node_count()) + " nodes, " + std::to_string(tracks) + " tracks in action 0, " +
         std::to_string(character.constraint_count()) + " constraint entries, " +
         std::to_string(character.mesh_vertex_count()) + " mesh vertices, " + std::to_string(bytes.size()) +
         " bytes";
}

void print_rows(const std::vector<Row>& rows) {
  std::printf("%-34s %10s %10s %10s %10s %10s  %s\n", "row", "target_us", "median_us", "p10_us", "p90_us", "max_us",
              "checksum");
  for (const Row& row : rows) {
    char target[32] = "-";
    if (row.target_us > 0) {
      std::snprintf(target, sizeof(target), "%.1f", row.target_us);
    }
    char checksum[32] = "-";
    if (row.has_checksum) {
      std::snprintf(checksum, sizeof(checksum), "%016llx", static_cast<unsigned long long>(row.checksum));
    }
    const double maximum = row.runs_us.empty() ? 0.0 : *std::max_element(row.runs_us.begin(), row.runs_us.end());
    std::printf("%-34s %10s %10.2f %10.2f %10.2f %10.2f  %s\n", row.id.c_str(), target, percentile(row.runs_us, 0.5),
                percentile(row.runs_us, 0.1), percentile(row.runs_us, 0.9), maximum, checksum);
  }
  std::printf("\ninputs:\n");
  for (const Row& row : rows) {
    std::printf("  %-32s %s; %s\n", row.id.c_str(), row.what.c_str(), row.input.c_str());
  }
}

std::string json_text(const std::string& text) {
  std::string out = "\"";
  for (const char c : text) {
    if (c == '"' || c == '\\') {
      out += '\\';
    }
    out += c;
  }
  return out + "\"";
}

bool write_json(const std::string& path, const Settings& settings, const std::vector<Row>& rows) {
  std::ofstream file(path, std::ios::binary);
  if (!file) {
    return false;
  }
  file << "{\n  \"cpu\": " << json_text(cpu_name()) << ",\n  \"compiler\": " << json_text(compiler_name())
       << ",\n  \"runs\": " << settings.runs << ",\n  \"quick\": " << (settings.quick ? "true" : "false")
       << ",\n  \"rows\": [\n";
  for (std::size_t index = 0; index < rows.size(); ++index) {
    const Row& row = rows[index];
    char numbers[256];
    const double maximum = row.runs_us.empty() ? 0.0 : *std::max_element(row.runs_us.begin(), row.runs_us.end());
    const double minimum = row.runs_us.empty() ? 0.0 : *std::min_element(row.runs_us.begin(), row.runs_us.end());
    std::snprintf(numbers, sizeof(numbers),
                  "\"target_us\": %.3f, \"median_us\": %.3f, \"p10_us\": %.3f, \"p90_us\": %.3f, \"min_us\": %.3f, "
                  "\"max_us\": %.3f",
                  row.target_us, percentile(row.runs_us, 0.5), percentile(row.runs_us, 0.1),
                  percentile(row.runs_us, 0.9), minimum, maximum);
    char checksum[32] = "";
    if (row.has_checksum) {
      std::snprintf(checksum, sizeof(checksum), "%016llx", static_cast<unsigned long long>(row.checksum));
    }
    file << "    {\"id\": " << json_text(row.id) << ", \"what\": " << json_text(row.what)
         << ", \"input\": " << json_text(row.input) << ", " << numbers
         << ", \"checksum\": " << (row.has_checksum ? json_text(checksum) : std::string("null")) << "}"
         << (index + 1 < rows.size() ? ",\n" : "\n");
  }
  file << "  ]\n}\n";
  return static_cast<bool>(file);
}

// Every action of every sample, 40 frames each: a checksum of all their results (and the
// time of one frame of each, as an extra row).
void sample_rows(const Settings& settings, const std::string& samples, std::vector<Row>& rows) {
  const char* names[] = {"bone_arm",  "both_arm",  "corrected_arm", "cutout_minimal", "drawing_swap", "face_pose",
                         "fold_arm",  "group_rig", "ik_arm",        "lever",          "live_arm",     "mesh_minimal",
                         "rail_ride", "sequence_minimal", "spring_hair",
                         "tail_follow",  // GAME-014: Curve Follow
                         "weighted_arm"};
  for (const char* name : names) {
    Loaded sample;
    if (!load_sample(samples + "/" + name + ".vchar.json", sample)) {
      continue;
    }
    const Character& character = *sample.character;
    std::vector<std::unique_ptr<Player>> players;
    for (std::uint32_t action = 0; action < std::max<std::uint32_t>(1, character.action_count()); ++action) {
      players.push_back(std::make_unique<Player>(character, character.action_count() == 0 ? kNone : action, 0.0));
    }
    // Both: the second data set too.
    if (character.corrected_mesh_count() > 0 && character.solve_binding_count() > 0) {
      players.push_back(std::make_unique<Player>(character, 0, 0.0));
      players.back()->instance.set_deformation(Deformation::corrections);
    }
    rows.push_back(play_row(settings, std::string("sample.") + name, "every action, frames 0 to 40 at 60 per second",
                            describe(character, sample.bytes), 0, players, 40));
  }
}

}  // namespace

int run(int argc, char** argv) {
  if (argc < 2) {
    std::fprintf(stderr, "usage: vecto_runtime_bench <samples directory> [--quick] [--runs N] [--json <file>]\n");
    return 2;
  }
  const std::string samples = argv[1];
  Settings settings;
  std::string json_path;
  for (int index = 2; index < argc; ++index) {
    const std::string argument = argv[index];
    if (argument == "--quick") {
      settings.quick = true;
      settings.runs = 5;
    } else if (argument == "--runs" && index + 1 < argc) {
      settings.runs = std::max(1, std::atoi(argv[++index]));
    } else if (argument == "--json" && index + 1 < argc) {
      json_path = argv[++index];
    } else {
      std::fprintf(stderr, "unknown argument %s\n", argument.c_str());
      return 2;
    }
  }
  const int frames = settings.quick ? 30 : 240;
  std::vector<Row> rows;

  // Built in code: no sample has 40 nodes, 60 tracks, two IK Chains and a Spring Chain, or a
  // 1,500-vertex corrected mesh with four weights per vertex and six sets.
  Loaded rig;
  Loaded corrected;
  if (!load_bytes(synthetic_bytes(synthetic_options(false, 0)), rig, "synthetic rig") ||
      !load_bytes(synthetic_bytes(synthetic_options(true, 0)), corrected, "synthetic corrected")) {
    return 1;
  }
  {
    auto players = players_of(*rig.character, 0, 1, 0.0);
    rows.push_back(play_row(settings, "animation_constraints", "pose(): action, FK, 2 IK Chains, Spring Chain, 20 quads",
                            "built in code: " + describe(*rig.character, rig.bytes), 5, players, frames));
  }
  {
    // Sub-timings of the row above: the same rig without its constraints, and without its
    // slots (and their 15 slot tracks).
    SyntheticOptions bare = synthetic_options(false, 0);
    bare.constraints = false;
    Loaded unconstrained;
    SyntheticOptions empty = synthetic_options(false, 0);
    empty.slots = false;
    Loaded unslotted;
    if (!load_bytes(synthetic_bytes(bare), unconstrained, "synthetic rig without constraints") ||
        !load_bytes(synthetic_bytes(empty), unslotted, "synthetic rig without slots")) {
      return 1;
    }
    auto players = players_of(*unconstrained.character, 0, 1, 0.0);
    rows.push_back(play_row(settings, "animation.sub.no_constraints", "pose() of the rig without IK and Spring Chain",
                            "built in code: " + describe(*unconstrained.character, unconstrained.bytes), 0, players,
                            frames));
    auto others = players_of(*unslotted.character, 0, 1, 0.0);
    rows.push_back(play_row(settings, "animation.sub.no_slots", "pose() of the rig without slots and slot tracks",
                            "built in code: " + describe(*unslotted.character, unslotted.bytes), 0, others, frames));
  }
  {
    auto players = players_of(*corrected.character, 0, 1, 0.0);
    rows.push_back(play_row(settings, "corrected_character",
                            "pose(): the rig above plus a 1,500-vertex mesh, 4 weights, 6 active correction sets",
                            "built in code: " + describe(*corrected.character, corrected.bytes), 20, players, frames));
  }
  {
    // The corrections share: the corrected character minus the rig alone.
    Row derived{"corrections_mode", "derived: corrected_character minus animation_constraints, per run",
                "built in code: 1,500 vertices, 4 weights, 6 sets of 5 shapes, 300 offsets each", 15};
    const Row& with = rows[rows.size() - 1];
    const Row& without = rows[0];  // animation_constraints
    for (std::size_t run = 0; run < with.runs_us.size() && run < without.runs_us.size(); ++run) {
      derived.runs_us.push_back(with.runs_us[run] - without.runs_us[run]);
    }
    rows.push_back(derived);
  }
  {
    auto players = players_of(*corrected.character, 0, 50, 0.137);
    rows.push_back(play_row(settings, "crowd_50", "50 instances of corrected_character, each posed once per frame",
                            "built in code: as corrected_character", 1000, players, settings.quick ? 10 : 60));
  }

  // Live Mesh: the Vecto-exported live_arm (no 600-triangle sample exists; it is the largest).
  Loaded live;
  if (!load_sample(samples + "/live_arm.vchar.json", live)) {
    return 1;
  }
  {
    const std::string input = "live_arm sample (527 solve triangles, 298 solve vertices, refinement 12, 648 render "
                              "vertices): " + describe(*live.character, live.bytes);
    {
      auto players = players_of(*live.character, 0, 1, 0.0);
      for (auto& player : players) {
        player->offset = 0;
      }
      rows.push_back(play_row(settings, "live_mesh_1", "pose() with one Live Mesh solve, frames sweep 0 to 6",
                              input, 100, players, frames));
    }
    {
      auto players = players_of(*live.character, 0, 3, 0.031);
      rows.push_back(play_row(settings, "live_mesh_3", "three instances of live_arm: three solves per frame",
                              "three live_arm instances (the samples hold no character with three solve meshes)", 300,
                              players, frames));
    }
    live_mesh_rows(settings, *live.character, rows);
  }
  {
    Row row{"factor_mesh", "Character::prepare_solve(): rebuild and factor the solve mesh",
            "live_arm sample, one solve mesh of 527 triangles", 1000};
    const int runs = settings.quick ? 5 : 51;
    for (int run = -1; run < runs; ++run) {
      Character fresh;
      if (Character::load(live.bytes, fresh).error != LoadError::none) {
        return 1;
      }
      const Clock::time_point from = Clock::now();
      fresh.prepare_solve();
      const Clock::time_point to = Clock::now();
      if (run >= 0) {
        row.runs_us.push_back(microseconds(from, to));
      }
    }
    rows.push_back(row);
  }
  {
    // About 1 MB: the corrected character with copies of its action.
    Loaded large;
    if (!load_bytes(synthetic_bytes(synthetic_options(true, 110)), large, "synthetic 1 MB")) {
      return 1;
    }
    Row row{"load_1mb", "Character::load(): validate a binary file in place, without textures",
            "built in code: corrected_character plus 110 more actions, " + std::to_string(large.bytes.size()) +
                " bytes",
            2000};
    const int runs = settings.quick ? 5 : 51;
    for (int run = -1; run < runs; ++run) {
      Character fresh;
      const Clock::time_point from = Clock::now();
      const LoadStatus status = Character::load(large.bytes, fresh);
      const Clock::time_point to = Clock::now();
      if (status.error != LoadError::none) {
        return 1;
      }
      if (run >= 0) {
        row.runs_us.push_back(microseconds(from, to));
      }
    }
    rows.push_back(row);
  }
  sample_rows(settings, samples, rows);

  std::printf("vecto_runtime_bench: %s, %s, single thread, %d runs per row%s\n\n", cpu_name().c_str(),
              compiler_name().c_str(), settings.runs, settings.quick ? " (quick)" : "");
  print_rows(rows);
  memory_report(samples);
  if (!json_path.empty() && !write_json(json_path, settings, rows)) {
    std::fprintf(stderr, "cannot write %s\n", json_path.c_str());
    return 1;
  }
  return 0;
}

}  // namespace vecto_runtime::bench

int main(int argc, char** argv) {
  return vecto_runtime::bench::run(argc, argv);
}
