// GAME-013: pose-driven corrections in a Game Character export (game_character_corrections.hpp).
#include "vecto/application/game_character_corrections.hpp"

#include "game_character_fit_weights.hpp"
#include "game_character_corrections_write.hpp"
#include "game_character_fit_drivers.hpp"
#include "game_character_delta_mush.hpp"  // GAME-014
#include "vecto_runtime/corrections_format.hpp"
#include "vecto_runtime_tools/character_data.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <memory>
#include <stdexcept>
#include <utility>

namespace vecto::application {
namespace {

namespace rt = vecto_runtime;
namespace tools = vecto_runtime::tools;
using corrections::Affine;
using corrections::FitMesh;
using corrections::Point2;
using corrections::PoseSample;
using corrections::MeshOut;
using corrections::SetOut;
using corrections::SkinOut;
using corrections::quantize;
using corrections::remove_solve_bindings;
using corrections::write_corrections;
using corrections::write_skins;
using corrections::Driver;
using corrections::Pair;
using corrections::add_fit_actions;
using corrections::bracket;
using corrections::driver_value;
using corrections::kRandomPoses;
using Status = GameCharacterStatus;
using Clock = std::chrono::steady_clock;

constexpr std::size_t kGridIntervals = 128;     // per driver; the grid also holds 0
constexpr std::size_t kInitialEvery = 16;       // a sample at every 16th grid value to start
constexpr double kRotationMargin = 15.0;        // degrees beyond the range the Actions use
constexpr double kStretchMargin = 0.05;
constexpr double kMarginShare = 0.25;           // of that range, when larger
constexpr double kSweepAim = 0.8;               // the sweeps aim below the Tolerance
constexpr double kDropShare = 0.002;            // offsets below this share of the Tolerance are not stored
constexpr std::size_t kMaximumRefinements = 512;
constexpr std::size_t kPairEvery = 4;           // two-driver grids: the truth at every 4th grid value of each
constexpr std::size_t kPairInitialEvery = 32;   // and a sample at every 32nd to start

const char* const kCancelled = "Export cancelled";

struct Loaded final {
  std::vector<std::uint8_t> bytes;
  rt::Character character;
};

std::unique_ptr<Loaded> load(const tools::CharacterData& data) {
  auto out = std::make_unique<Loaded>();
  out->bytes = tools::encode_binary(data);
  if (const auto status = rt::Character::load(out->bytes, out->character); !status.ok())
    throw std::runtime_error("The runtime rejects the fitted character: " + status.message);
  return out;
}

// The character without its Actions and its constraint program: the base of the sweeps and
// random poses, which pose the Bones by forward kinematics only.
tools::CharacterData without_motion(const tools::CharacterData& data) {
  auto out = data;
  out.actions.clear();
  out.tracks.clear();
  out.keys.clear();
  out.event_keys.clear();
  out.constraints.clear();
  out.constraint_targets.clear();
  out.bone_rests.clear();
  return out;
}

// Frames of an Action that the conformance reference compares: 0 to its end, without the end
// of a looping Action.
std::vector<double> action_frames(const rt::ActionRecord& action) {
  std::vector<double> frames;
  const auto last = static_cast<std::int64_t>(std::floor(static_cast<double>(action.duration) + 1e-9));
  for (std::int64_t frame = 0; frame <= last; ++frame) {
    if (action.loop != 0 && frame > 0 && static_cast<double>(frame) >= action.duration - 1e-9) break;
    frames.push_back(static_cast<double>(frame));
  }
  return frames;
}

// --- One binding -----------------------------------------------------------------------

struct Progress final {
  const GameCharacterFitReport* report{};  // GAME-040: with the part and the joint
  std::stop_token stop;
  std::size_t done{}, total{};
  std::string part;                 // GAME-040: the binding being fitted
  std::size_t joint{}, joints{};    // GAME-040: the joint being swept, 1-based; 0 outside the sweeps
  void step() {
    if (stop.stop_requested()) throw std::runtime_error(kCancelled);
    ++done;
    if (report && *report) (*report)({std::min(done, total), total, part, joint, joints});  // GAME-040
  }
};

class BindingFit final {
 public:
  BindingFit(const tools::CharacterData& data, const Loaded& truth, std::uint32_t solve, double tolerance,
             Progress& progress)
      : data_(data), truth_(truth), solve_(solve), tolerance_(tolerance), progress_(progress) {}
  // GAME-014: a Weighted binding with Delta Mush: its meshes and Bones from `source`, its truth
  // from Vecto (game_character_delta_mush.hpp) instead of the runtime's Live Mesh.
  BindingFit(const tools::CharacterData& data, const Loaded& truth, corrections::DeltaMushSource source,
             double tolerance, Progress& progress)
      : data_(data), truth_(truth), solve_(rt::kNone), tolerance_(tolerance), progress_(progress),
        mush_(std::move(source)) {}

  // Steps 1 to 4: drivers, poses, weights and shapes.
  void fit() {
    collect_meshes();
    base_ = without_motion(data_);
    sample_rest();
    sample_actions();
    make_drivers();
    sample_sweeps();
    std::vector<PoseSample> poses = actions_;
    poses.insert(poses.end(), sweeps_.begin(), sweeps_.end());
    for (std::size_t m = 0; m < meshes_.size(); ++m) corrections::fit_weights(meshes_[m], m, poses);
    make_shapes();
    refine();
    fit_pairs();
  }

  const std::vector<FitMesh>& meshes() const { return meshes_; }

  // The skins, sets (drivers numbered from `first_driver`) and drivers this binding writes.
  void output(std::vector<SkinOut>& skins, std::vector<MeshOut>& meshes, std::vector<rt::CorrectionDriverRecord>& drivers,
              std::size_t& bytes, std::size_t& kept_drivers, std::size_t& samples, std::size_t& pair_sets) const {
    std::vector<std::uint32_t> written(drivers_.size(), rt::kNone);
    const auto write_driver = [&](std::size_t d) {
      if (written[d] == rt::kNone) {
        const auto& driver = drivers_[d];
        written[d] = static_cast<std::uint32_t>(drivers.size());
        drivers.push_back({static_cast<std::uint32_t>(driver.kind), driver.node, driver.reference, driver.rest});
        bytes += sizeof(rt::CorrectionDriverRecord);
        ++kept_drivers;
      }
      return written[d];
    };
    for (std::size_t m = 0; m < meshes_.size(); ++m) {
      const auto& mesh = meshes_[m];
      SkinOut skin;
      skin.mesh = mesh.mesh;
      for (std::size_t b = 0; b < mesh.bones.size(); ++b) {
        const auto& bind = mesh.binds[b];
        skin.bones.push_back({mesh.bones[b], static_cast<float>(bind[0]), static_cast<float>(bind[1]),
                              static_cast<float>(bind[2]), static_cast<float>(bind[3]), static_cast<float>(bind[4]),
                              static_cast<float>(bind[5])});
      }
      for (std::size_t v = 0; v < mesh.rest.size(); ++v) {
        rt::VertexWeightRecord record{};
        for (std::size_t k = 0; k < 4; ++k) {
          record.bones |= static_cast<std::uint32_t>(mesh.influences[v][k]) << (8 * k);
          record.weight[k] = mesh.weights[v][k];
        }
        skin.weights.push_back(record);
      }
      skins.push_back(std::move(skin));
      MeshOut out;
      out.mesh = mesh.mesh;
      out.tolerance = static_cast<float>(tolerance_);
      bytes += sizeof(rt::CorrectedMeshRecord);
      for (std::size_t d = 0; d < drivers_.size(); ++d) {
        const auto& driver = drivers_[d];
        SetOut set;
        bool any = false;
        for (const auto g : driver.samples) {
          set.samples.push_back(static_cast<float>(driver.values[g]));
          set.shapes.push_back(quantize(driver.shapes[g][m], drop()));
          any = any || !set.shapes.back().deltas.empty();
        }
        if (!any) continue;  // the skinning alone follows this driver
        set.driver = write_driver(d);
        bytes += sizeof(rt::CorrectionSetRecord) + set.samples.size() * sizeof(float);
        samples += set.samples.size();
        for (const auto& shape : set.shapes)
          bytes += sizeof(rt::CorrectionShapeRecord) + shape.deltas.size() * sizeof(rt::CorrectionDeltaRecord);
        out.sets.push_back(std::move(set));
      }
      for (const auto& pair : pairs_) {
        SetOut set;
        bool any = false;
        for (const auto s0 : pair.samples_0) set.samples.push_back(static_cast<float>(pair_value(pair, 0, s0)));
        for (const auto s1 : pair.samples_1) set.samples.push_back(static_cast<float>(pair_value(pair, 1, s1)));
        set.count_1 = static_cast<std::uint32_t>(pair.samples_1.size());
        for (const auto s0 : pair.samples_0)
          for (const auto s1 : pair.samples_1) {
            set.shapes.push_back(quantize(pair.shapes[pair.point(s0, s1)][m], drop()));
            any = any || !set.shapes.back().deltas.empty();
          }
        if (!any) continue;  // the one-driver sets already follow this mesh
        set.driver = write_driver(pair.driver_0);
        set.driver_1 = write_driver(pair.driver_1);
        bytes += sizeof(rt::CorrectionSetRecord) + set.samples.size() * sizeof(float);
        samples += set.samples.size();
        for (const auto& shape : set.shapes)
          bytes += sizeof(rt::CorrectionShapeRecord) + shape.deltas.size() * sizeof(rt::CorrectionDeltaRecord);
        ++pair_sets;
        out.sets.push_back(std::move(set));
      }
      meshes.push_back(std::move(out));
    }
  }

  // Step 5: the written character posed by the runtime with corrections against the truth.
  struct Measured final {
    double max{}, p95{};
    std::vector<double> mesh_max, mesh_p95;
    std::size_t mesh{};  // where the largest drift is
    std::uint32_t action{rt::kNone};
    double frame{};
    bool test_pose{};
  };
  Measured measure(const tools::CharacterData& written) {
    Measured result;
    result.mesh_max.assign(meshes_.size(), 0.0);
    std::vector<std::vector<double>> distances(meshes_.size());
    const auto compare = [&](rt::Instance& instance, const PoseSample& truth, bool test_pose) {
      PoseSample posed;
      progress_.step();
      if (!corrections::sample_pose(instance, scratch_, truth.action, truth.frame, meshes_, posed))
        throw std::runtime_error("A corrected part is not drawn by the runtime.");
      for (std::size_t m = 0; m < meshes_.size(); ++m)
        for (std::size_t v = 0; v < meshes_[m].rest.size(); ++v) {
          const auto& a = posed.vertices[m][v];
          const auto& b = truth.vertices[m][v];
          const double distance = std::hypot(a[0] - b[0], a[1] - b[1]);
          distances[m].push_back(distance);
          result.mesh_max[m] = std::max(result.mesh_max[m], distance);
          if (distance > result.max) {
            result.max = distance;
            result.mesh = m;
            result.action = test_pose ? rt::kNone : truth.action;
            result.frame = truth.frame;
            result.test_pose = test_pose;
          }
        }
    };
    {
      const auto loaded = load(written);
      rt::Instance instance(loaded->character);
      instance.set_deformation(rt::Deformation::corrections);
      for (const auto& pose : actions_) compare(instance, pose, false);
    }
    {
      auto variant = without_motion(written);
      add_fit_actions(variant, drivers_, random_, pairs_);
      const auto loaded = load(variant);
      rt::Instance instance(loaded->character);
      instance.set_deformation(rt::Deformation::corrections);
      for (const auto& pose : sweeps_) compare(instance, pose, true);
      for (const auto& pose : randoms_) compare(instance, pose, true);
      for (const auto& pose : pair_poses_) compare(instance, pose, true);
    }
    std::vector<double> all;
    for (std::size_t m = 0; m < meshes_.size(); ++m) {
      auto& list = distances[m];
      result.mesh_p95.push_back(percentile(list));
      all.insert(all.end(), list.begin(), list.end());
    }
    result.p95 = percentile(all);
    return result;
  }

  // The sweeps were not all brought within the Tolerance: the size budget or the refinement
  // limit ran out first.
  // The size budget ran out while fitting the sweeps or a two-driver grid.
  bool budget_used() const { return !sweeps_reached_ || pairs_budget_; }
  // The largest random-pose drift of the one-driver shapes alone (the fit's own estimate).
  double single_drift() const { return single_drift_; }
  std::size_t sweep_and_random_poses() const { return sweeps_.size() + randoms_.size(); }
  std::size_t action_poses() const { return actions_.size(); }

 private:
  static double percentile(std::vector<double>& values) {
    if (values.empty()) return 0;
    const auto at = static_cast<std::size_t>(std::ceil(0.95 * static_cast<double>(values.size()))) - 1;
    std::nth_element(values.begin(), values.begin() + static_cast<std::ptrdiff_t>(at), values.end());
    return values[at];
  }

  double drop() const { return tolerance_ * kDropShare; }

  // GAME-014: the Delta Mush truth replaces the vertices the runtime drew for `pose`.
  void apply_truth(PoseSample& pose) const {
    if (mush_.truth) mush_.truth(pose, meshes_, pose.vertices);
  }

  // GAME-014: the meshes and Bones of a Delta Mush binding.
  void collect_mush_meshes() {
    std::vector<double> lengths;
    for (const auto node : mush_.bones) lengths.push_back(static_cast<double>(data_.nodes.at(node).length));
    if (mush_.bones.size() > rt::kMaximumSkinBones) throw std::runtime_error("The binding has more than 255 Bones.");
    for (const auto index : mush_.meshes) {
      FitMesh mesh;
      mesh.mesh = index;
      const auto& record = data_.meshes.at(index);
      mesh.node = record.node;
      for (std::uint32_t v = 0; v < record.vertex_count; ++v) {
        const auto& vertex = data_.mesh_vertices.at(record.first_vertex + v);
        mesh.rest.push_back({static_cast<double>(vertex.x), static_cast<double>(vertex.y)});
      }
      mesh.bones = mush_.bones;
      mesh.lengths = lengths;
      meshes_.push_back(std::move(mesh));
    }
  }

  void collect_meshes() {
    if (mush_.truth) return collect_mush_meshes();  // GAME-014
    const auto& binding = data_.solve_bindings.at(solve_);
    std::vector<std::uint32_t> bones;
    std::vector<double> lengths;
    for (std::uint32_t b = binding.first_bone; b < binding.first_bone + binding.bone_count; ++b) {
      const auto node = data_.solve_bones.at(b).node;
      if (std::ranges::find(bones, node) != bones.end()) continue;
      bones.push_back(node);
      lengths.push_back(static_cast<double>(data_.nodes.at(node).length));
    }
    if (bones.size() > rt::kMaximumSkinBones) throw std::runtime_error("The binding has more than 255 Bones.");
    for (const auto& solved : data_.solved_meshes) {
      if (solved.solve < binding.first_mesh || solved.solve >= binding.first_mesh + binding.mesh_count) continue;
      FitMesh mesh;
      mesh.mesh = solved.mesh;
      const auto& record = data_.meshes.at(solved.mesh);
      mesh.node = record.node;
      for (std::uint32_t v = 0; v < record.vertex_count; ++v) {
        const auto& vertex = data_.mesh_vertices.at(record.first_vertex + v);
        mesh.rest.push_back({static_cast<double>(vertex.x), static_cast<double>(vertex.y)});
      }
      mesh.bones = bones;
      mesh.lengths = lengths;
      meshes_.push_back(std::move(mesh));
    }
    if (meshes_.empty()) throw std::runtime_error("The binding moves no mesh attachment.");
  }

  // The setup pose by forward kinematics: the binds and every driver's rest value.
  void sample_rest() {
    const auto loaded = load(base_);
    rt::Instance instance(loaded->character);
    if (!corrections::sample_pose(instance, scratch_, rt::kNone, 0, meshes_, rest_))
      throw std::runtime_error("A part of the binding is not drawn at rest.");
    for (auto& mesh : meshes_) {
      mesh.binds.clear();
      for (const auto bone : mesh.bones) {
        Affine bind = corrections::compose(corrections::inverse(rest_.carried[bone]), rest_.carried[mesh.node]);
        for (auto& entry : bind) entry = static_cast<double>(static_cast<float>(entry));  // as stored
        mesh.binds.push_back(bind);
      }
    }
  }

  // The truth at the setup pose and at every Action frame, with constraints.
  void sample_actions() {
    rt::Instance instance(truth_.character);
    const auto& character = truth_.character;
    PoseSample pose;
    pose.kind = PoseSample::Kind::rest;
    if (!corrections::sample_pose(instance, scratch_, rt::kNone, 0, meshes_, pose))
      throw std::runtime_error("A part of the binding is not drawn at rest.");
    apply_truth(pose);  // GAME-014
    actions_.push_back(pose);
    for (std::uint32_t a = 0; a < character.action_count(); ++a)
      for (const double frame : action_frames(character.action(a))) {
        progress_.step();
        PoseSample sample;
        sample.kind = PoseSample::Kind::action;
        if (!corrections::sample_pose(instance, scratch_, a, frame, meshes_, sample))
          continue;  // the Action hides the part: nothing to fit there
        sample.action = a;
        sample.frame = frame;
        apply_truth(sample);  // GAME-014
        actions_.push_back(std::move(sample));
      }
  }

  void add_driver(Driver driver) {
    driver.rest = 0;
    driver.rest = static_cast<float>(rt::correction_driver_raw(
        driver.kind, rest_.carried[driver.node].data(), rest_.joint[driver.node].data(),
        driver.reference == rt::kNone ? nullptr : rest_.carried[driver.reference].data()));
    const bool rotation = driver.kind == rt::CorrectionDriverKind::rotation;
    double low = 0;
    double high = 0;
    for (const auto& pose : actions_) {
      const double value = driver_value(driver, pose);
      low = std::min(low, value);
      high = std::max(high, value);
    }
    const double margin = std::max(rotation ? kRotationMargin : kStretchMargin, kMarginShare * (high - low));
    low -= margin;
    high += margin;
    const auto& node = data_.nodes.at(driver.node);
    if (rotation) {
      if ((node.flags & rt::kNodeFlagLimit) != 0) {
        const double limit_low = static_cast<double>(node.limit_min) - driver.channel_rest;
        const double limit_high = static_cast<double>(node.limit_max) - driver.channel_rest;
        if (limit_low <= 0 && limit_high >= 0) {
          low = std::max(low, limit_low);
          high = std::min(high, limit_high);
        }
      }
      low = std::max(low, -179.0);
      high = std::min(high, 179.0);
    } else {
      low = std::max(low, 0.2 - driver.channel_rest);  // a stretch stays above 0.2
    }
    driver.low = low;
    driver.high = high;
    for (std::size_t g = 0; g <= kGridIntervals; ++g)
      driver.grid.push_back(low + (high - low) * static_cast<double>(g) / static_cast<double>(kGridIntervals));
    const auto spacing = (high - low) / static_cast<double>(kGridIntervals);
    if (std::ranges::none_of(driver.grid, [&](double value) { return std::abs(value) < spacing * 1e-6; })) {
      driver.grid.push_back(0.0);
      std::ranges::sort(driver.grid);
    }
    for (std::size_t g = 0; g < driver.grid.size(); ++g)
      if (std::abs(driver.grid[g]) < spacing * 1e-6) {
        driver.grid[g] = 0.0;
        driver.zero = g;
      }
    drivers_.push_back(std::move(driver));
  }

  void make_drivers() {
    for (const auto bone : meshes_.front().bones) {
      const auto& node = data_.nodes.at(bone);
      Driver rotation;
      rotation.kind = rt::CorrectionDriverKind::rotation;
      rotation.node = bone;
      rotation.reference = node.parent;
      rotation.channel = rt::Channel::rotate;
      rotation.channel_rest = static_cast<double>(node.rotate);
      add_driver(std::move(rotation));
      // A stretch an Action keys gets its own driver.
      const bool stretched = std::ranges::any_of(data_.tracks, [&](const rt::TrackRecord& track) {
        return track.target_kind == static_cast<std::uint32_t>(rt::TargetKind::node) && track.target == bone &&
               track.channel == static_cast<std::uint32_t>(rt::Channel::stretch);
      });
      if (stretched) {
        Driver stretch;
        stretch.kind = rt::CorrectionDriverKind::stretch;
        stretch.node = bone;
        stretch.channel = rt::Channel::stretch;
        stretch.channel_rest = static_cast<double>(node.stretch);
        add_driver(std::move(stretch));
      }
    }
    // Random poses within the drivers' ranges (a fixed sequence, so every export is the same).
    std::uint64_t state = 0x9E3779B97F4A7C15ULL;
    const auto next = [&state] {
      state = state * 6364136223846793005ULL + 1442695040888963407ULL;
      return static_cast<double>(state >> 11) / 9007199254740992.0;
    };
    random_.assign(drivers_.size(), {});
    for (std::uint32_t r = 0; r < kRandomPoses; ++r)
      for (std::size_t d = 0; d < drivers_.size(); ++d)
        random_[d].push_back(drivers_[d].low + (drivers_[d].high - drivers_[d].low) * next());
  }

  // The truth of every sweep and random pose (forward kinematics), read from the runtime's Live Mesh.
  void sample_sweeps() {
    auto variant = base_;
    add_fit_actions(variant, drivers_, random_, {});
    const auto loaded = load(variant);
    rt::Instance instance(loaded->character);
    for (std::size_t d = 0; d < drivers_.size(); ++d) {
      auto& driver = drivers_[d];
      progress_.joint = d + 1;  // GAME-040
      progress_.joints = drivers_.size();  // GAME-040
      for (std::size_t g = 0; g < driver.grid.size(); ++g) {
        progress_.step();
        PoseSample pose;
        pose.kind = PoseSample::Kind::sweep;
        if (!corrections::sample_pose(instance, scratch_, static_cast<std::uint32_t>(d), static_cast<double>(g),
                                      meshes_, pose))
          throw std::runtime_error("A part of the binding is not drawn in a joint sweep.");
        pose.action = static_cast<std::uint32_t>(d);
        pose.frame = static_cast<double>(g);
        pose.driver = static_cast<std::uint32_t>(d);
        pose.grid = static_cast<std::uint32_t>(g);
        apply_truth(pose);  // GAME-014
        driver.values.push_back(driver_value(driver, pose));
        sweeps_.push_back(std::move(pose));
      }
      // The read values must increase along the grid to serve as samples.
      for (std::size_t g = 1; g < driver.values.size(); ++g)
        if (!(static_cast<float>(driver.values[g]) > static_cast<float>(driver.values[g - 1])))
          throw std::runtime_error("A joint of the binding does not follow its sweep.");
    }
    progress_.joint = 0;  // GAME-040: the random poses move every joint
    const auto random_action = static_cast<std::uint32_t>(drivers_.size());
    for (std::uint32_t r = 0; r < kRandomPoses; ++r) {
      progress_.step();
      PoseSample pose;
      pose.kind = PoseSample::Kind::random;
      if (!corrections::sample_pose(instance, scratch_, random_action, static_cast<double>(r), meshes_, pose)) continue;
      pose.action = random_action;
      pose.frame = static_cast<double>(r);
      apply_truth(pose);  // GAME-014
      randoms_.push_back(std::move(pose));
    }
    for (auto* list : {&actions_, &sweeps_, &randoms_})
      for (auto& pose : *list) {
        pose.drivers.clear();
        for (const auto& driver : drivers_) pose.drivers.push_back(driver_value(driver, pose));
      }
  }

  // Step 4: at each sweep pose, the rest-space offset of every vertex that brings the skinned
  // vertex onto the truth (the skinning is linear in the offset).
  void make_shapes() {
    for (std::size_t s = 0; s < sweeps_.size(); ++s) {
      const auto& pose = sweeps_[s];
      auto& driver = drivers_[pose.driver];
      if (driver.shapes.empty()) driver.shapes.resize(driver.grid.size());
      auto& shape = driver.shapes[pose.grid];
      shape.resize(meshes_.size());
      for (std::size_t m = 0; m < meshes_.size(); ++m) {
        shape[m].assign(meshes_[m].rest.size(), {0, 0});
        if (pose.grid == driver.zero) continue;  // rest: nothing to correct
        for (std::size_t v = 0; v < meshes_[m].rest.size(); ++v) {
          std::array<double, 4> j{};
          const auto skinned = corrections::skin(meshes_[m], m, pose, v, 0, 0, &j);
          const double rx = pose.vertices[m][v][0] - skinned[0];
          const double ry = pose.vertices[m][v][1] - skinned[1];
          const double det = j[0] * j[3] - j[1] * j[2];
          if (!(std::abs(det) > 1e-12)) continue;
          shape[m][v] = {(j[3] * rx - j[2] * ry) / det, (-j[1] * rx + j[0] * ry) / det};
        }
      }
    }
    for (auto& driver : drivers_) {
      for (std::size_t g = 0; g < driver.grid.size(); g += kInitialEvery) driver.samples.push_back(g);
      driver.samples.push_back(driver.zero);
      driver.samples.push_back(driver.grid.size() - 1);
      std::ranges::sort(driver.samples);
      driver.samples.erase(std::unique(driver.samples.begin(), driver.samples.end()), driver.samples.end());
    }
  }

  // The offset of vertex `v` of mesh `m` that the drivers' current samples give at `pose`.
  Point2 offset(const PoseSample& pose, std::size_t m, std::size_t v) const {
    Point2 sum{0, 0};
    for (std::size_t d = 0; d < drivers_.size(); ++d) {
      const auto& driver = drivers_[d];
      const auto& samples = driver.samples;
      const double value = pose.drivers[d];
      std::size_t lower = 0;
      double share = 0;
      if (value >= driver.values[samples.back()]) {
        lower = samples.size() - 2;
        share = 1;
      } else if (value > driver.values[samples.front()]) {
        while (lower + 2 < samples.size() && value >= driver.values[samples[lower + 1]]) ++lower;
        const double from = driver.values[samples[lower]];
        const double to = driver.values[samples[lower + 1]];
        share = (value - from) / (to - from);
      }
      const auto& a = driver.shapes[samples[lower]][m][v];
      const auto& b = driver.shapes[samples[lower + 1]][m][v];
      sum[0] += a[0] + (b[0] - a[0]) * share;
      sum[1] += a[1] + (b[1] - a[1]) * share;
    }
    for (const auto& pair : pairs_) {
      const auto more = pair_offset(pair, pose, m, v);
      sum[0] += more[0];
      sum[1] += more[1];
    }
    return sum;
  }

  // The value of a two-driver grid's driver `axis` (0 or 1) at its grid position `position`.
  double pair_value(const Pair& pair, int axis, std::size_t position) const {
    if (axis == 0) return drivers_[pair.driver_0].values[pair.grid_0[position]];
    return drivers_[pair.driver_1].values[pair.grid_1[position]];
  }

  // The offset of vertex `v` of mesh `m` that a two-driver grid gives at `pose`: the bilinear
  // blend of the shapes around the drivers' values, as the runtime blends a set of two drivers.
  Point2 pair_offset(const Pair& pair, const PoseSample& pose, std::size_t m, std::size_t v) const {
    std::size_t lower_0 = 0, lower_1 = 0;
    double share_0 = 0, share_1 = 0;
    bracket(pair.samples_0.size(), [&](std::size_t i) { return pair_value(pair, 0, pair.samples_0[i]); },
            pose.drivers[pair.driver_0], lower_0, share_0);
    bracket(pair.samples_1.size(), [&](std::size_t i) { return pair_value(pair, 1, pair.samples_1[i]); },
            pose.drivers[pair.driver_1], lower_1, share_1);
    Point2 sum{0, 0};
    for (std::size_t corner = 0; corner < 4; ++corner) {
      const std::size_t step_0 = corner & 1u;
      const std::size_t step_1 = corner >> 1;
      const double weight = (step_0 != 0 ? share_0 : 1.0 - share_0) * (step_1 != 0 ? share_1 : 1.0 - share_1);
      if (weight == 0.0) continue;
      const auto& shape = pair.shapes[pair.point(pair.samples_0[lower_0 + step_0], pair.samples_1[lower_1 + step_1])];
      sum[0] += weight * shape[m][v][0];
      sum[1] += weight * shape[m][v][1];
    }
    return sum;
  }

  double error(const PoseSample& pose) const {
    double largest = 0;
    for (std::size_t m = 0; m < meshes_.size(); ++m)
      for (std::size_t v = 0; v < meshes_[m].rest.size(); ++v) {
        const auto delta = offset(pose, m, v);
        const auto skinned = corrections::skin(meshes_[m], m, pose, v, delta[0], delta[1]);
        largest = std::max(largest, std::hypot(skinned[0] - pose.vertices[m][v][0], skinned[1] - pose.vertices[m][v][1]));
      }
    return largest;
  }

  std::size_t shape_bytes() const {
    std::size_t bytes = 0;
    for (const auto& driver : drivers_)
      for (const auto g : driver.samples)
        for (std::size_t m = 0; m < meshes_.size(); ++m)
          bytes += sizeof(rt::CorrectionShapeRecord) + sizeof(float) +
                   quantize(driver.shapes[g][m], drop()).deltas.size() * sizeof(rt::CorrectionDeltaRecord);
    for (const auto& pair : pairs_)
      for (std::size_t m = 0; m < meshes_.size(); ++m) {
        bytes += sizeof(rt::CorrectionSetRecord) + (pair.samples_0.size() + pair.samples_1.size()) * sizeof(float);
        for (const auto s0 : pair.samples_0)
          for (const auto s1 : pair.samples_1)
            bytes += sizeof(rt::CorrectionShapeRecord) +
                     quantize(pair.shapes[pair.point(s0, s1)][m], drop()).deltas.size() * sizeof(rt::CorrectionDeltaRecord);
      }
    return bytes;
  }

  // Step 4 continued: the worst sweep pose's grid value becomes a sample, until every sweep is
  // within the aim or the budget is used.
  void refine() {
    std::vector<double> errors(sweeps_.size());
    for (std::size_t s = 0; s < sweeps_.size(); ++s) errors[s] = error(sweeps_[s]);
    sweeps_reached_ = false;
    for (std::size_t round = 0; round < kMaximumRefinements; ++round) {
      if (progress_.stop.stop_requested()) throw std::runtime_error(kCancelled);
      std::size_t worst = sweeps_.size();
      for (std::size_t s = 0; s < sweeps_.size(); ++s) {
        const auto& pose = sweeps_[s];
        const auto& samples = drivers_[pose.driver].samples;
        if (std::ranges::find(samples, std::size_t{pose.grid}) != samples.end()) continue;
        if (worst == sweeps_.size() || errors[s] > errors[worst]) worst = s;
      }
      if (worst == sweeps_.size() || errors[worst] <= kSweepAim * tolerance_) {
        sweeps_reached_ = true;
        return;
      }
      if (shape_bytes() > kGameCharacterCorrectionsBudget) return;
      auto& driver = drivers_[sweeps_[worst].driver];
      driver.samples.push_back(sweeps_[worst].grid);
      std::ranges::sort(driver.samples);
      for (std::size_t s = 0; s < sweeps_.size(); ++s)
        if (sweeps_[s].driver == sweeps_[worst].driver) errors[s] = error(sweeps_[s]);
    }
  }

  // Whether a driver's one-driver shapes move any vertex (the mesh bends at that joint).
  bool bends(std::size_t d) const {
    const auto& driver = drivers_[d];
    for (const auto g : driver.samples)
      for (const auto& mesh : driver.shapes[g])
        for (const auto& offset : mesh)
          if (std::hypot(offset[0], offset[1]) > drop()) return true;
    return false;
  }

  // Step 5: two-driver grids while the random poses, which move every joint at once, miss the
  // aim. Candidates are two drivers of a Bone and its parent Bone that both bend the mesh; the
  // one moved most in the worst random pose is fitted first.
  void fit_pairs() {
    std::vector<double> errors(randoms_.size());
    const auto update = [&] {
      for (std::size_t r = 0; r < randoms_.size(); ++r) errors[r] = error(randoms_[r]);
    };
    update();
    single_drift_ = errors.empty() ? 0.0 : *std::ranges::max_element(errors);
    if (!sweeps_reached_ || randoms_.empty()) return;  // the sweeps already used the budget or the rounds
    std::vector<std::pair<std::size_t, std::size_t>> candidates;
    const auto parent = [&](std::size_t d) { return data_.nodes.at(drivers_[d].node).parent; };
    for (std::size_t a = 0; a < drivers_.size(); ++a)
      for (std::size_t b = a + 1; b < drivers_.size(); ++b)
        if ((parent(b) == drivers_[a].node || parent(a) == drivers_[b].node) && bends(a) && bends(b))
          candidates.emplace_back(a, b);
    while (!candidates.empty()) {
      const auto worst = static_cast<std::size_t>(std::ranges::max_element(errors) - errors.begin());
      if (errors[worst] <= kSweepAim * tolerance_) return;
      if (shape_bytes() > kGameCharacterCorrectionsBudget) {
        pairs_budget_ = true;
        return;
      }
      const auto& pose = randoms_[worst];
      const auto moved = [&](std::size_t d) {
        const auto& driver = drivers_[d];
        return std::abs(pose.drivers[d]) / std::max(driver.high - driver.low, 1e-9);
      };
      const auto best = std::ranges::max_element(candidates, {}, [&](const auto& candidate) {
        return moved(candidate.first) * moved(candidate.second);
      });
      fit_pair(best->first, best->second);
      candidates.erase(best);
      update();
    }
  }

  // One two-driver grid: the truth on a grid of both drivers, the offsets the other sets leave
  // there, then samples added at its worst grid point until the grid is within the aim.
  void fit_pair(std::size_t a, std::size_t b) {
    Pair pair;
    pair.driver_0 = a;
    pair.driver_1 = b;
    const auto axis = [](const Driver& driver, std::vector<std::size_t>& grid, std::vector<std::size_t>& samples) {
      for (std::size_t g = 0; g < driver.grid.size(); g += kPairEvery) grid.push_back(g);
      grid.push_back(driver.zero);
      grid.push_back(driver.grid.size() - 1);
      std::ranges::sort(grid);
      grid.erase(std::unique(grid.begin(), grid.end()), grid.end());
      for (std::size_t position = 0; position < grid.size(); ++position)
        if (grid[position] % kPairInitialEvery == 0 || grid[position] == driver.zero || position + 1 == grid.size())
          samples.push_back(position);
    };
    axis(drivers_[a], pair.grid_0, pair.samples_0);
    axis(drivers_[b], pair.grid_1, pair.samples_1);
    // The truth at every grid point (forward kinematics, the runtime's Live Mesh).
    std::vector<PoseSample> poses;
    {
      auto variant = base_;
      add_fit_actions(variant, drivers_, random_, {pair});
      const auto loaded = load(variant);
      rt::Instance instance(loaded->character);
      const auto local_action = static_cast<std::uint32_t>(drivers_.size() + 1);
      const auto count = pair.grid_0.size() * pair.grid_1.size();
      progress_.total += 2 * count;
      for (std::size_t k = 0; k < count; ++k) {
        progress_.step();
        PoseSample pose;
        pose.kind = PoseSample::Kind::random;
        if (!corrections::sample_pose(instance, scratch_, local_action, static_cast<double>(k), meshes_, pose))
          throw std::runtime_error("A part of the binding is not drawn when two joints move together.");
        pose.action = static_cast<std::uint32_t>(drivers_.size() + 1 + pairs_.size());  // as measure() adds it
        pose.frame = static_cast<double>(k);
        apply_truth(pose);  // GAME-014
        for (const auto& driver : drivers_) pose.drivers.push_back(driver_value(driver, pose));
        poses.push_back(std::move(pose));
      }
    }
    // The offset that brings each skinned vertex, with every other set, onto the truth; and the
    // linear part of its skinning, through which the grid's own offset moves it.
    std::vector<std::vector<std::vector<std::array<double, 4>>>> linear(poses.size());
    pair.shapes.resize(poses.size());
    for (std::size_t k = 0; k < poses.size(); ++k) {
      const auto& pose = poses[k];
      pair.shapes[k].resize(meshes_.size());
      linear[k].resize(meshes_.size());
      for (std::size_t m = 0; m < meshes_.size(); ++m) {
        pair.shapes[k][m].assign(meshes_[m].rest.size(), {0, 0});
        linear[k][m].assign(meshes_[m].rest.size(), {0, 0, 0, 0});
        for (std::size_t v = 0; v < meshes_[m].rest.size(); ++v) {
          const auto delta = offset(pose, m, v);
          auto& j = linear[k][m][v];
          const auto skinned = corrections::skin(meshes_[m], m, pose, v, delta[0], delta[1], &j);
          const double rx = pose.vertices[m][v][0] - skinned[0];
          const double ry = pose.vertices[m][v][1] - skinned[1];
          const double det = j[0] * j[3] - j[1] * j[2];
          if (!(std::abs(det) > 1e-12)) continue;
          pair.shapes[k][m][v] = {(j[3] * rx - j[2] * ry) / det, (-j[1] * rx + j[0] * ry) / det};
        }
      }
    }
    pairs_.push_back(std::move(pair));
    auto& added = pairs_.back();
    const auto n1 = added.grid_1.size();
    // The grid's error at a grid point: its blended offset against the offset it should give
    // there, through the skinning's linear part.
    const auto grid_error = [&](std::size_t k) {
      double largest = 0;
      for (std::size_t m = 0; m < meshes_.size(); ++m)
        for (std::size_t v = 0; v < meshes_[m].rest.size(); ++v) {
          const auto blended = pair_offset(added, poses[k], m, v);
          const auto& want = added.shapes[k][m][v];
          const auto& j = linear[k][m][v];
          const double dx = blended[0] - want[0];
          const double dy = blended[1] - want[1];
          largest = std::max(largest, std::hypot(j[0] * dx + j[2] * dy, j[1] * dx + j[3] * dy));
        }
      return largest;
    };
    for (std::size_t round = 0; round < kMaximumRefinements; ++round) {
      if (progress_.stop.stop_requested()) throw std::runtime_error(kCancelled);
      std::size_t worst = poses.size();
      double worst_error = 0;
      for (std::size_t k = 0; k < poses.size(); ++k) {
        const bool kept = std::ranges::find(added.samples_0, k / n1) != added.samples_0.end() &&
                          std::ranges::find(added.samples_1, k % n1) != added.samples_1.end();
        if (kept) continue;
        const double e = grid_error(k);
        if (worst == poses.size() || e > worst_error) {
          worst = k;
          worst_error = e;
        }
      }
      if (worst == poses.size() || worst_error <= kSweepAim * tolerance_) break;
      if (shape_bytes() > kGameCharacterCorrectionsBudget) {
        pairs_budget_ = true;
        break;
      }
      for (auto [samples, position] : {std::pair{&added.samples_0, worst / n1}, std::pair{&added.samples_1, worst % n1}})
        if (std::ranges::find(*samples, position) == samples->end()) {
          samples->push_back(position);
          std::ranges::sort(*samples);
        }
    }
    pair_poses_.insert(pair_poses_.end(), std::make_move_iterator(poses.begin()), std::make_move_iterator(poses.end()));
  }

  const tools::CharacterData& data_;
  const Loaded& truth_;
  std::uint32_t solve_;
  double tolerance_;
  Progress& progress_;
  tools::CharacterData base_;
  rt::Pose scratch_;
  std::vector<FitMesh> meshes_;
  PoseSample rest_;
  std::vector<PoseSample> actions_, sweeps_, randoms_;
  std::vector<Driver> drivers_;
  std::vector<std::vector<double>> random_;  // per driver, per random pose: the channel offset
  bool sweeps_reached_{};
  std::vector<Pair> pairs_;             // the two-driver grids
  std::vector<PoseSample> pair_poses_;  // their truth at every grid point
  bool pairs_budget_{};                 // the size budget ran out in a two-driver grid
  double single_drift_{};
  corrections::DeltaMushSource mush_;  // GAME-014: empty for a Live Mesh binding
};

std::string units(double value) {
  char text[32];
  std::snprintf(text, sizeof text, "%.2g", value);
  return text;
}

GameCharacterRow* row_with_id(GameCharacterPlan& plan, const std::string& id) {
  const auto found = std::ranges::find(plan.rows, id, &GameCharacterRow::id);
  return found == plan.rows.end() ? nullptr : &*found;
}

const char* const kPending =
    "Mesh, Corrections: the game moves it with its Bones plus fitted corrections. Fitted when you export; the drift "
    "shows then.";

}  // namespace

std::string game_character_corrections_row_id(const core::Uuid& binding) { return binding.text() + ":corrections"; }

void plan_game_character_corrections(GameCharacterPlan& plan, const std::set<std::string>& excluded) {
  const auto mode = plan.settings.deformation;
  if (mode == core::GameCharacterDeformation::live_mesh) return;
  for (auto& binding : plan.bindings) {
    if (!binding.live_mesh) continue;
    auto* row = row_with_id(plan, binding.id.text());
    if (!row || row->status != Status::live) continue;
    if (mode == core::GameCharacterDeformation::corrections) {
      row->status = Status::converted;
      row->reason = kPending;
      binding.corrections = true;
      continue;
    }
    GameCharacterRow corrections;
    corrections.id = game_character_corrections_row_id(binding.id);
    corrections.source = binding.id;
    corrections.name = row->name;
    corrections.feature = row->feature;
    corrections.status = Status::converted;
    corrections.reason = kPending;
    corrections.excluded = excluded.contains(corrections.id);
    binding.corrections = !corrections.excluded;
    plan.rows.push_back(std::move(corrections));
  }
}

std::string fit_game_character_corrections(std::string json, GameCharacterPlan& plan, GameCharacterAtlas& atlas,
                                           const GameCharacterFitReport& progress_report,  // GAME-040
                                           std::stop_token stop, const core::Document* rest) {
  atlas.corrections.clear();
  // GAME-014: Weighted bindings with Delta Mush (with the rest document for their truth).
  std::vector<std::size_t> mush_bindings;
  for (std::size_t b = 0; rest && b < plan.bindings.size(); ++b)
    if (plan.bindings[b].delta_mush) mush_bindings.push_back(b);
  const bool any = std::ranges::any_of(atlas.solves, [&](const GameCharacterSolve& solve) {
    return plan.bindings.at(solve.binding).corrections;
  });
  if (!any && mush_bindings.empty()) return json;
  const bool both = plan.settings.deformation == core::GameCharacterDeformation::both;
  const double tolerance = plan.settings.tolerance;

  tools::CharacterData data;
  std::string error;
  if (!tools::read_json(json, data, error))
    throw std::runtime_error("The runtime cannot read the exported character: " + error);
  if (data.solve_bindings.size() != atlas.solves.size())
    throw std::runtime_error("The exported Live Mesh bindings do not match the plan.");
  const auto truth = load(data);

  Progress progress;
  progress.report = &progress_report;
  progress.stop = stop;
  // Steps: about every Action frame, sweep and random pose, sampled once and measured once.
  std::size_t action_frames_total = 1;
  for (std::uint32_t a = 0; a < truth->character.action_count(); ++a)
    action_frames_total += action_frames(truth->character.action(a)).size();

  struct Fitted final {
    std::size_t solve{};
    std::unique_ptr<BindingFit> fit;
    GameCharacterCorrection summary;
    Clock::time_point start;
    bool mush{};  // GAME-014: a Delta Mush binding (no solve data)
  };
  std::vector<Fitted> fitted;
  std::vector<std::pair<std::size_t, std::string>> failed;  // solve index, reason
  for (std::size_t s = 0; s < atlas.solves.size(); ++s) {
    const auto& binding = plan.bindings.at(atlas.solves[s].binding);
    if (!binding.corrections) continue;
    const auto bones = data.solve_bindings[s].bone_count;
    progress.total += 2 * (action_frames_total + bones * (kGridIntervals + 2) + kRandomPoses);
  }
  for (const auto b : mush_bindings)  // GAME-014
    progress.total += 2 * (action_frames_total + plan.bindings[b].bones.size() * (kGridIntervals + 2) + kRandomPoses);
  std::vector<std::pair<std::size_t, std::string>> failed_mush;  // GAME-014: binding index, reason
  std::vector<SkinOut> skins;
  std::vector<MeshOut> meshes;
  std::vector<rt::CorrectionDriverRecord> drivers;
  // GAME-040: the progress names the binding being fitted by its report row's name.
  // GAME-014: by binding index, so a Delta Mush binding (no solve) is named too.
  const auto part_name = [&plan](std::size_t b) {
    const auto id = plan.bindings.at(b).id.text();
    const auto row = std::ranges::find(plan.rows, id, &GameCharacterRow::id);
    return row != plan.rows.end() ? row->name : std::string();
  };
  for (std::size_t s = 0; s < atlas.solves.size(); ++s) {
    if (!plan.bindings.at(atlas.solves[s].binding).corrections) continue;
    progress.part = part_name(atlas.solves[s].binding);  // GAME-040
    progress.joint = progress.joints = 0;  // GAME-040
    Fitted entry;
    entry.solve = s;
    entry.start = Clock::now();
    entry.summary.binding = atlas.solves[s].binding;
    entry.summary.tolerance = tolerance;
    entry.fit = std::make_unique<BindingFit>(data, *truth, static_cast<std::uint32_t>(s), tolerance, progress);
    try {
      entry.fit->fit();
    } catch (const std::exception& problem) {
      if (stop.stop_requested()) throw std::runtime_error(kCancelled);
      failed.emplace_back(s, problem.what());
      continue;
    }
    entry.fit->output(skins, meshes, drivers, entry.summary.bytes, entry.summary.drivers, entry.summary.samples,
                      entry.summary.pairs);
    entry.summary.single_drift = entry.fit->single_drift();
    fitted.push_back(std::move(entry));
  }
  // GAME-014: each Weighted binding with Delta Mush, fitted to Vecto's Delta Mush.
  for (const auto b : mush_bindings) {
    progress.part = part_name(b);  // GAME-040
    progress.joint = progress.joints = 0;  // GAME-040
    Fitted entry;
    entry.mush = true;
    entry.start = Clock::now();
    entry.summary.binding = b;
    entry.summary.tolerance = tolerance;
    try {
      entry.fit = std::make_unique<BindingFit>(
          data, *truth, corrections::delta_mush_source(*rest, plan, atlas, data, b), tolerance, progress);
      entry.fit->fit();
    } catch (const std::exception& problem) {
      if (stop.stop_requested()) throw std::runtime_error(kCancelled);
      failed_mush.emplace_back(b, problem.what());
      continue;
    }
    entry.fit->output(skins, meshes, drivers, entry.summary.bytes, entry.summary.drivers, entry.summary.samples,
                      entry.summary.pairs);
    entry.summary.single_drift = entry.fit->single_drift();
    fitted.push_back(std::move(entry));
  }
  const bool live_fitted = std::ranges::any_of(fitted, [](const Fitted& entry) { return !entry.mush; });

  auto out = data;
  if (!fitted.empty()) {
    write_skins(out, skins);
    write_corrections(out, drivers, meshes);
    // Step 5, on the written data (still with its solve data, so measured as Both, posed with
    // corrections); the drift values are then stored with each mesh.
    // GAME-014: without solve data (Delta Mush alone) the measured form is Corrections.
    out.info.export_mode = static_cast<std::uint32_t>(out.solve_bindings.empty() ? rt::ExportMode::corrections
                                                                                : rt::ExportMode::both);
    for (auto& entry : fitted) {
      progress.part = part_name(entry.summary.binding);  // GAME-040
      progress.joint = progress.joints = 0;  // GAME-040
      const auto measured = entry.fit->measure(out);
      const auto& fit_meshes = entry.fit->meshes();
      for (std::size_t m = 0; m < fit_meshes.size(); ++m)
        for (auto& mesh : meshes)
          if (mesh.mesh == fit_meshes[m].mesh) {
            mesh.drift_max = static_cast<float>(measured.mesh_max[m]);
            mesh.drift_p95 = static_cast<float>(measured.mesh_p95[m]);
          }
      auto& summary = entry.summary;
      summary.drift_max = measured.max;
      summary.drift_p95 = measured.p95;
      summary.reached = measured.max <= tolerance;
      const auto mesh = fit_meshes[measured.mesh].mesh;
      for (const auto& attachment : data.attachments)
        if (attachment.kind == static_cast<std::uint32_t>(rt::AttachmentKind::mesh) && attachment.data == mesh)
          summary.part = std::string(data.text(attachment.name));
      if (!measured.test_pose && measured.action != rt::kNone) {
        summary.action = std::string(truth->character.string(truth->character.action(measured.action).name));
        summary.frame = measured.frame;
      }
      if (!summary.reached)
        summary.problem = entry.fit->budget_used()
                              ? "the size budget is used up"
                              : "joints moving together bend it more than the corrections follow";
      // In Front (GAME-012) re-stacks only Live Mesh triangles: an Action keying In Front on one of the
      // binding's Bones leaves its corrected meshes in their rest triangle order.
      // (GAME-014: a Delta Mush binding has no solve data and In Front changes nothing for it.)
      const auto& binding = entry.mush ? rt::SolveBindingRecord{} : data.solve_bindings[entry.solve];
      for (std::uint32_t b = binding.first_bone; b < binding.first_bone + binding.bone_count; ++b)
        summary.rest_order = summary.rest_order || std::ranges::any_of(data.tracks, [&](const rt::TrackRecord& track) {
          return track.target_kind == static_cast<std::uint32_t>(rt::TargetKind::node) &&
                 track.target == data.solve_bones[b].node &&
                 track.channel == static_cast<std::uint32_t>(rt::Channel::in_front);
        });
      summary.seconds = std::chrono::duration<double>(Clock::now() - entry.start).count();
    }
    write_corrections(out, drivers, meshes);
    // GAME-014: Both only when a Live Mesh binding was fitted (Delta Mush alone has no solve data).
    out.info.export_mode =
        static_cast<std::uint32_t>(both && live_fitted ? rt::ExportMode::both : rt::ExportMode::corrections);
  }
  // Corrections: the fitted bindings' solve data is not written.
  std::vector<bool> remove(atlas.solves.size(), false);
  if (!both)
    for (const auto& entry : fitted)
      if (!entry.mush) remove[entry.solve] = true;  // GAME-014: Delta Mush has none
  remove_solve_bindings(out, remove);
  for (std::size_t s = atlas.solves.size(); s-- > 0;)
    if (remove[s]) atlas.solves.erase(atlas.solves.begin() + static_cast<std::ptrdiff_t>(s));
  (void)load(out);  // the written form must load

  // Rows and the summary.
  for (const auto& entry : fitted) {
    const auto& summary = entry.summary;
    const auto& id = plan.bindings.at(summary.binding).id;
    // GAME-014: a Delta Mush binding has one row, its own.
    auto* row = row_with_id(plan, both && !entry.mush ? game_character_corrections_row_id(id) : id.text());
    if (row) {
      row->status = Status::converted;
      row->drift = summary.drift_max;
      row->drift_action = summary.action;  // GAME-040: empty with no frame: a joint sweep or random pose
      row->drift_frame = summary.action.empty() ? std::nullopt : std::optional<double>(summary.frame);
      const std::string kind = entry.mush ? "Weighted with Delta Mush, Corrections" : "Mesh, Corrections";
      const std::string instead = entry.mush ? "Turn Delta Mush off for plain Weighted (Live), or raise the Tolerance."
                                             : "Use Live Mesh or Both.";
      if (summary.reached) {
        const std::string where = summary.action.empty() ? std::string("a test pose")
                                                         : "frame " + units(summary.frame) + " of " + summary.action;
        row->reason = kind + ": largest drift " + units(summary.drift_max) + " px (" + summary.part + ", " + where +
                      "); 95 % of points within " + units(summary.drift_p95) + " px.";
      } else {
        row->reason = kind + ": largest drift " + units(summary.drift_max) + " px, more than the Tolerance " +
                      units(summary.tolerance) + " px: " + summary.problem + ". " + instead;
      }
      if (summary.rest_order)
        row->reason += " Its Bones' keyed In Front does not change its stacking: Corrections draw the rest order; use "
                       "Live Mesh or Both for folds.";
    }
    atlas.corrections.push_back(summary);
  }
  for (const auto& [s, reason] : failed) {
    const auto& id = plan.bindings.at(atlas.solves.at(s).binding).id;
    if (auto* row = row_with_id(plan, both ? game_character_corrections_row_id(id) : id.text())) {
      row->status = both ? Status::not_in_output : Status::live;
      std::string text = reason;
      while (!text.empty() && text.back() == '.') text.pop_back();
      row->reason = "Corrections could not be fitted (" + text + "), so its Live Mesh data is written.";
    }
  }
  // GAME-014: a Delta Mush binding that could not be fitted is skinned by its painted weights alone.
  for (const auto& [b, reason] : failed_mush)
    if (auto* row = row_with_id(plan, plan.bindings.at(b).id.text())) {
      std::string text = reason;
      while (!text.empty() && text.back() == '.') text.pop_back();
      row->status = Status::converted;
      row->reason = "Delta Mush could not be fitted (" + text + "): the game skins it by its painted weights without "
                    "Delta Mush.";
    }
  if (out.corrected_meshes.empty()) return json;  // nothing fitted: the Live Mesh form stays
  return tools::write_json(out);
}

std::string game_character_corrections_line(const GameCharacterAtlas& atlas) {
  if (atlas.corrections.empty()) return {};
  const auto worst = std::ranges::max_element(atlas.corrections, {}, &GameCharacterCorrection::drift_max);
  double p95 = 0;
  for (const auto& correction : atlas.corrections) p95 = std::max(p95, correction.drift_p95);
  const std::string where =
      worst->action.empty() ? std::string("a test pose") : "frame " + units(worst->frame) + " of " + worst->action;
  return "Corrections: largest drift " + units(worst->drift_max) + " px (" + worst->part + ", " + where + "); 95 % of "
         "points within " + units(p95) + " px.";
}

}  // namespace vecto::application
