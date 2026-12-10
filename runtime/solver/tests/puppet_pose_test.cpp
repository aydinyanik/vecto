// Standalone pose test of the shared Mesh solver (GAME-002).
//
// Reads the meshes, Bones, pin recipes and poses Vecto dumped (tests/puppet_solver_dump.cpp
// writes tests/data/puppet_solver_reference.txt), poses them with this library alone and
// compares every number with the one Vecto produced, bit for bit: Vecto and the runtime
// compile the solver with the same floating-point rule (contraction off, no fast-math;
// decision D8). A warm solve must not allocate.
//
//   vecto-runtime-solver-tests <reference>

#include "vecto/core/puppet_pose.hpp"

#include <algorithm>
#include <bit>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <memory>
#include <new>
#include <span>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace {
std::size_t g_allocations = 0;
}  // namespace

// Counts allocations, so the test can prove a warm solve allocates nothing.
void* operator new(std::size_t size) {
  ++g_allocations;
  if (void* memory = std::malloc(size == 0 ? 1 : size)) return memory;
  std::abort();
}
void operator delete(void* memory) noexcept { std::free(memory); }
void operator delete(void* memory, std::size_t) noexcept { std::free(memory); }

namespace {
using namespace vecto::core;

using Tokens = std::vector<std::string>;

std::map<std::string, Tokens> read_reference(const char* path) {
  std::map<std::string, Tokens> result;
  std::ifstream file(path, std::ios::binary);
  std::string line;
  while (std::getline(file, line)) {
    std::istringstream words(line);
    std::string key, token;
    words >> key;
    Tokens tokens;
    while (words >> token) tokens.push_back(token);
    result[key] = std::move(tokens);
  }
  return result;
}

std::uint64_t hex(std::string_view text) {
  std::uint64_t value = 0;
  std::from_chars(text.data(), text.data() + text.size(), value, 16);
  return value;
}
std::uint64_t integer(const std::string& token) {
  std::uint64_t value = 0;
  std::from_chars(token.data() + 1, token.data() + token.size(), value);
  return value;
}
double real(const std::string& token) { return std::bit_cast<double>(hex(std::string_view(token).substr(1))); }
float single(const std::string& token) {
  return std::bit_cast<float>(static_cast<std::uint32_t>(hex(std::string_view(token).substr(1))));
}

// Builds lines in the reference format and compares each with the reference line of the
// same key.
class Check final {
public:
  explicit Check(const std::map<std::string, Tokens>& reference) : reference_(reference) {}

  Check& key(std::string name) {
    key_ = std::move(name);
    tokens_.clear();
    return *this;
  }
  Check& d(double value) {
    char buffer[24];
    std::snprintf(buffer, sizeof buffer, "d%016llx",
                  static_cast<unsigned long long>(std::bit_cast<std::uint64_t>(value)));
    tokens_.emplace_back(buffer);
    return *this;
  }
  Check& f(float value) {
    char buffer[16];
    std::snprintf(buffer, sizeof buffer, "f%08lx", static_cast<unsigned long>(std::bit_cast<std::uint32_t>(value)));
    tokens_.emplace_back(buffer);
    return *this;
  }
  Check& i(std::uint64_t value) {
    tokens_.push_back("i" + std::to_string(value));
    return *this;
  }
  Check& none() {
    tokens_.emplace_back("n");
    return *this;
  }
  Check& p(Point value) { return d(value.x).d(value.y); }
  void end() {
    ++lines_;
    const auto found = reference_.find(key_);
    if (found == reference_.end()) return fail("missing in the reference");
    const auto& expected = found->second;
    if (expected.size() != tokens_.size()) return fail("has " + std::to_string(tokens_.size()) + " values, expected " +
                                                       std::to_string(expected.size()));
    for (std::size_t k = 0; k < tokens_.size(); ++k) {
      ++values_;
      const auto& got = tokens_[k];
      const auto& want = expected[k];
      if (got == want) continue;
      ++different_;
      return fail("value " + std::to_string(k) + ": " + got + " != " + want);
    }
  }
  void fail(const std::string& message) {
    ++failures_;
    if (failures_ <= 20) std::fprintf(stderr, "FAIL %s: %s\n", key_.c_str(), message.c_str());
  }
  [[nodiscard]] int report() const {
    std::printf("%zu lines, %zu values compared, %zu not bitwise equal, %zu failures\n", lines_, values_, different_,
                failures_);
    return failures_ == 0 && lines_ > 0 ? 0 : 1;
  }

private:
  const std::map<std::string, Tokens>& reference_;
  std::string key_;
  Tokens tokens_;
  std::size_t lines_{}, values_{}, different_{}, failures_{};
};

std::string join(const std::string& a, const std::string& b) { return a + "." + b; }

const Tokens& at(const std::map<std::string, Tokens>& reference, const std::string& key) {
  static const Tokens empty;
  const auto found = reference.find(key);
  if (found == reference.end()) std::fprintf(stderr, "FAIL reference has no %s\n", key.c_str());
  return found == reference.end() ? empty : found->second;
}

std::shared_ptr<PuppetMesh> read_mesh(const std::map<std::string, Tokens>& reference, const std::string& name) {
  auto mesh = std::make_shared<PuppetMesh>();
  const auto& rest = at(reference, join(name, "rest"));
  for (std::size_t k = 0; k + 1 < rest.size(); k += 2) mesh->rest.push_back({real(rest[k]), real(rest[k + 1])});
  const auto& triangles = at(reference, join(name, "triangles"));
  for (std::size_t k = 0; k + 2 < triangles.size(); k += 3)
    mesh->triangles.push_back({std::uint32_t(integer(triangles[k])), std::uint32_t(integer(triangles[k + 1])),
                               std::uint32_t(integer(triangles[k + 2]))});
  const auto& boundary = at(reference, join(name, "boundary"));
  for (std::size_t k = 0; k + 1 < boundary.size(); k += 2)
    mesh->boundary.push_back({std::uint32_t(integer(boundary[k])), std::uint32_t(integer(boundary[k + 1]))});
  for (const auto& c : at(reference, join(name, "component"))) mesh->vertex_component.push_back(std::uint32_t(integer(c)));
  mesh->components = std::uint32_t(integer(at(reference, join(name, "components")).at(0)));
  mesh->spacing = real(at(reference, join(name, "spacing")).at(0));
  mesh->fingerprint = integer(at(reference, join(name, "fingerprint")).at(0));
  mesh->index();
  return mesh;
}

void pose_out(Check& check, const std::string& name, const PuppetPose& pose) {
  check.key(join(name, "positions"));
  for (const auto& q : pose.positions) check.p(q);
  check.end();
  check.key(join(name, "linear"));
  for (const auto& l : pose.linear) check.d(l[0]).d(l[1]).d(l[2]).d(l[3]);
  check.end();
  check.key(join(name, "held"));
  for (const auto& [rest, offset] : pose.pins) check.p(rest).p(offset);
  check.end();
  check.key(join(name, "reach")).d(pose.pin_reach).end();
}

std::vector<Point> points(const Tokens& tokens) {
  std::vector<Point> result;
  for (std::size_t k = 0; k + 1 < tokens.size(); k += 2) result.push_back({real(tokens[k]), real(tokens[k + 1])});
  return result;
}

AffineTransform map_of(const Tokens& t) {
  return {real(t.at(0)), real(t.at(1)), real(t.at(2)), real(t.at(3)), real(t.at(4)), real(t.at(5))};
}

std::size_t g_warm_allocations = 0;

// Section A: a Mesh binding as the game poses it, from the pin recipe and Bone maps.
void check_rig(const std::map<std::string, Tokens>& reference, Check& check, const std::string& name) {
  const auto& config = at(reference, join(name, "config"));
  if (config.size() < 5) return;
  const auto engine = static_cast<PuppetEngine>(integer(config[1]));
  const auto refinement = std::uint32_t(integer(config[2]));
  std::vector<double> depths;
  for (std::size_t b = 0; reference.count(join(name, "bone." + std::to_string(b))); ++b)
    depths.push_back(real(at(reference, join(name, "bone." + std::to_string(b))).at(4)));
  const auto samples = points(at(reference, join(name, "samples")));
  const auto parts = integer(at(reference, join(name, "pose0.parts")).at(0));
  std::vector<std::shared_ptr<PuppetMesh>> meshes;
  for (std::size_t p = 0; p < parts; ++p) {
    const auto mesh_name = join(name, "part" + std::to_string(p) + ".mesh");
    meshes.push_back(read_mesh(reference, mesh_name));
    const auto& bounds = meshes.back()->bounds;
    check.key(join(mesh_name, "bounds")).d(bounds.x).d(bounds.y).d(bounds.width).d(bounds.height).end();
  }
  // The recipe, located again on the stored meshes.
  std::vector<PuppetPinRecipe> recipe;
  const auto count = integer(at(reference, join(name, "recipe")).at(0));
  for (std::size_t r = 0; r < count; ++r) {
    const auto key = join(name, "recipe." + std::to_string(r));
    const auto& t = at(reference, key);
    PuppetPinRecipe pin;
    pin.part = std::uint32_t(integer(t.at(0)));
    pin.bone = std::uint32_t(integer(t.at(1)));
    pin.type = static_cast<PuppetPinType>(integer(t.at(2)));
    pin.rest = {real(t.at(3)), real(t.at(4))};
    // The game reads the location from the file, as stored here.
    pin.where.triangle = std::uint32_t(integer(t.at(5)));
    pin.where.weights = {real(t.at(6)), real(t.at(7)), real(t.at(8))};
    recipe.push_back(pin);
    PuppetMeshLocation where;
    if (const auto found = puppet_pin_location(*meshes.at(pin.part), pin.rest)) where = *found;
    check.key(key).i(pin.part).i(pin.bone).i(std::uint64_t(pin.type)).p(pin.rest).i(where.triangle)
        .d(where.weights[0]).d(where.weights[1]).d(where.weights[2]).end();
  }
  // Per part: what holds over frames (system, spread, depth reach).
  struct Part final {
    std::vector<std::size_t> pins;  // recipe indices
    std::shared_ptr<const PuppetSystem> system;
    PuppetReach spread, reach;
    std::vector<double> in_front;
    PuppetPose pose;
    std::vector<float> depth, order;
  };
  std::vector<Part> state(parts);
  PuppetWorkspace workspace;
  for (std::size_t p = 0; p < parts; ++p) {
    auto& part = state[p];
    std::vector<PuppetMeshPin> pins;
    std::vector<Point> rests;
    for (std::size_t r = 0; r < recipe.size(); ++r)
      if (recipe[r].part == p) {
        part.pins.push_back(r);
        pins.push_back(pin_from(recipe[r], {}, depths.at(recipe[r].bone)));
        rests.push_back(recipe[r].rest);
        part.in_front.push_back(depths.at(recipe[r].bone));
      }
    // The Field stiffness Vecto sampled per triangle, when the binding has one.
    std::vector<float> stiffness;
    const auto stiffness_key = join(name, "part" + std::to_string(p) + ".stiffness");
    if (reference.count(stiffness_key))
      for (const auto& s : at(reference, stiffness_key)) stiffness.push_back(single(s));
    if (!pins.empty()) part.system = build_puppet_system(meshes[p], pins, engine, stiffness);
    part.spread = puppet_spread(*meshes[p]);
    if (puppet_depth_varies(part.in_front)) part.reach = puppet_reach(*meshes[p], rests);
  }
  for (std::size_t k = 0; reference.count(join(name, "pose" + std::to_string(k) + ".parts")); ++k) {
    const auto pose_name = join(name, "pose" + std::to_string(k));
    std::vector<AffineTransform> maps;
    for (std::size_t b = 0; b < depths.size(); ++b) maps.push_back(map_of(at(reference, join(pose_name, "map." + std::to_string(b)))));
    std::vector<std::optional<Point>> pin_points(recipe.size());
    for (std::size_t p = 0; p < parts; ++p) {
      auto& part = state[p];
      const auto& mesh = *meshes[p];
      std::vector<PuppetMeshPin> pins;
      for (const auto r : part.pins) pins.push_back(pin_from(recipe[r], maps.at(recipe[r].bone), depths.at(recipe[r].bone)));
      pose_puppet_part(mesh, part.system.get(), pins, engine, refinement, workspace, part.pose);
      // Posing again with everything warm allocates nothing.
      const auto before = g_allocations;
      pose_puppet_part(mesh, part.system.get(), pins, engine, refinement, workspace, part.pose);
      g_warm_allocations += g_allocations - before;
      const double base = part.in_front.empty() ? 0.0 : part.in_front.front();
      part.depth.clear();
      if (puppet_depth_varies(part.in_front)) puppet_part_depth(mesh, part.in_front, part.reach, base, part.depth);
      puppet_part_order(mesh, part.depth, base, part.spread, part.order);

      const auto part_name = join(pose_name, "part" + std::to_string(p));
      check.key(join(part_name, "pins"));
      for (const auto r : part.pins) check.i(r);
      check.end();
      pose_out(check, part_name, part.pose);
      check.key(join(part_name, "depth"));
      for (const auto v : part.depth) check.f(v);
      check.end();
      check.key(join(part_name, "depth_base")).d(base).end();
      check.key(join(part_name, "spread"));
      for (const auto v : part.spread.distance.at(0)) check.f(v);
      check.end();
      check.key(join(part_name, "order"));
      for (const auto v : part.order) check.f(v);
      check.end();
      check.key(join(part_name, "mapped"));
      for (const auto& q : samples) check.p(puppet_map_point(mesh, part.pose, q));
      check.end();
      for (const auto r : part.pins) pin_points[r] = puppet_map_point(mesh, part.pose, recipe[r].rest);
    }
    check.key(join(pose_name, "pin_points"));
    for (const auto& q : pin_points) q ? check.p(*q) : check.none();
    check.end();
  }
}

PuppetMeshPin read_pin(const Tokens& t) {
  PuppetMeshPin pin;
  pin.type = static_cast<PuppetPinType>(integer(t.at(0)));
  pin.where.triangle = std::uint32_t(integer(t.at(1)));
  pin.where.weights = {real(t.at(2)), real(t.at(3)), real(t.at(4))};
  pin.rest = {real(t.at(5)), real(t.at(6))};
  pin.position = {real(t.at(7)), real(t.at(8))};
  pin.rotation = real(t.at(9));
  pin.scale = real(t.at(10));
  pin.amount = real(t.at(11));
  pin.extent = real(t.at(12));
  pin.in_front = real(t.at(13));
  return pin;
}

// Section B: the solver with every pin type, on the first stored mesh.
void check_solver(const std::map<std::string, Tokens>& reference, Check& check) {
  const auto mesh = read_mesh(reference, "A1.part0.mesh");
  const auto samples = points(at(reference, "A1.samples"));
  for (const auto engine : {PuppetEngine::rigid, PuppetEngine::flexible}) {
    const std::string name = engine == PuppetEngine::rigid ? "B.rigid" : "B.flexible";
    std::vector<PuppetMeshPin> pins;
    for (std::size_t i = 0; reference.count(join(name, "pose0.pin." + std::to_string(i))); ++i)
      pins.push_back(read_pin(at(reference, join(name, "pose0.pin." + std::to_string(i)))));
    const auto system = build_puppet_system(mesh, pins, engine);
    if (!system) {
      check.key(join(name, "system")).none().end();
      continue;
    }
    check.key(join(name, "system")).i(system->key).d(system->penalty).i(system->rigid.nonzeros())
        .i(system->similar.nonzeros()).i(system->bytes()).end();
    check.key(join(name, "weights"));
    for (const auto w : system->weights) check.d(w);
    check.end();
    check.key(join(name, "bias"));
    for (const auto b : system->bias) check.d(b);
    check.end();
    check.key(join(name, "anchored"));
    for (const auto a : system->anchored) check.i(a);
    check.end();
    PuppetWorkspace workspace;
    PuppetPose pose;
    for (std::size_t k = 0; reference.count(join(name, "pose" + std::to_string(k) + ".refinement")); ++k) {
      const auto pose_name = join(name, "pose" + std::to_string(k));
      std::vector<PuppetMeshPin> posed;
      for (std::size_t i = 0; i < pins.size(); ++i) posed.push_back(read_pin(at(reference, join(pose_name, "pin." + std::to_string(i)))));
      const auto refinement = std::uint32_t(integer(at(reference, join(pose_name, "refinement")).at(0)));
      solve_puppet(*system, posed, engine, refinement, workspace, pose);
      pose_out(check, join(pose_name, "solved"), pose);
      std::vector<std::array<Point, 2>> targets;
      for (const auto& pin : posed)
        if (puppet_pin_places(pin.type)) targets.push_back({pin.rest, pin.position});
      puppet_hold_pins(*mesh, pose, targets);
      pose_out(check, join(pose_name, "held"), pose);
      std::vector<Point> mapped;
      check.key(join(pose_name, "mapped"));
      for (const auto& q : samples) {
        mapped.push_back(puppet_map_point(*mesh, pose, q));
        check.p(mapped.back());
      }
      check.end();
      check.key(join(pose_name, "rest_points"));
      for (std::size_t s = 0; s < mapped.size(); s += 7) {
        const auto rest = puppet_rest_point(*mesh, pose, mapped[s]);
        rest ? check.p(*rest) : check.none();
      }
      check.end();
    }
  }
}
}  // namespace

int main(int argc, char** argv) {
  if (argc < 2) {
    std::fprintf(stderr, "usage: vecto-runtime-solver-tests <reference>\n");
    return 2;
  }
  const auto reference = read_reference(argv[1]);
  if (reference.empty()) {
    std::fprintf(stderr, "cannot read %s\n", argv[1]);
    return 2;
  }
  Check check(reference);
  for (const char* name : {"A1", "A2", "A3"}) check_rig(reference, check, name);
  check_solver(reference, check);
  const int result = check.report();
  std::printf("allocations in warm solves: %zu\n", g_warm_allocations);
  return result == 0 && g_warm_allocations == 0 ? 0 : 1;
}
