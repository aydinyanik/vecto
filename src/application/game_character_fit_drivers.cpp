// GAME-013: the drivers of the corrections fit and the Actions that pose them
// (game_character_fit_drivers.hpp).
#include "game_character_fit_drivers.hpp"

#include <string>
#include <utility>

namespace vecto::application::corrections {

namespace rt = vecto_runtime;
namespace tools = vecto_runtime::tools;

double driver_value(const Driver& driver, const PoseSample& pose) {
  const double* reference = driver.reference == rt::kNone ? nullptr : pose.carried[driver.reference].data();
  const double raw =
      rt::correction_driver_raw(driver.kind, pose.carried[driver.node].data(), pose.joint[driver.node].data(), reference);
  return rt::correction_driver_value(driver.kind, raw, driver.rest);
}

void add_fit_actions(tools::CharacterData& data, const std::vector<Driver>& drivers,
                     const std::vector<std::vector<double>>& random, const std::vector<Pair>& pairs) {
  const auto add = [&](const std::string& name, std::uint32_t frames,
                       const std::vector<std::pair<const Driver*, std::vector<double>>>& tracks) {
    rt::ActionRecord action{};
    action.id = data.intern("vecto-fit-" + name);
    action.name = data.intern(name);
    action.frame_rate = data.info.frame_rate > 0 ? data.info.frame_rate : 30.0F;
    action.duration = static_cast<float>(frames - 1);
    action.root_motion_node = rt::kNone;
    action.first_track = static_cast<std::uint32_t>(data.tracks.size());
    action.track_count = static_cast<std::uint32_t>(tracks.size());
    action.first_event_key = static_cast<std::uint32_t>(data.event_keys.size());
    for (const auto& [driver, offsets] : tracks) {
      rt::TrackRecord track{};
      track.target_kind = static_cast<std::uint32_t>(rt::TargetKind::node);
      track.target = driver->node;
      track.channel = static_cast<std::uint32_t>(driver->channel);
      track.first_key = static_cast<std::uint32_t>(data.keys.size());
      track.key_count = frames;
      for (std::uint32_t frame = 0; frame < frames; ++frame) {
        rt::KeyRecord key{};
        key.frame = static_cast<float>(frame);
        key.value = static_cast<float>(driver->channel_rest + offsets[frame]);
        key.interpolation = static_cast<std::uint32_t>(rt::Interpolation::linear);
        data.keys.push_back(key);
      }
      data.tracks.push_back(track);
    }
    data.actions.push_back(action);
  };
  for (std::size_t d = 0; d < drivers.size(); ++d)
    add("sweep " + std::to_string(d), static_cast<std::uint32_t>(drivers[d].grid.size()), {{&drivers[d], drivers[d].grid}});
  std::vector<std::pair<const Driver*, std::vector<double>>> tracks;
  for (std::size_t d = 0; d < drivers.size(); ++d) tracks.push_back({&drivers[d], random[d]});
  add("random", kRandomPoses, tracks);
  for (std::size_t p = 0; p < pairs.size(); ++p) {
    const auto& pair = pairs[p];
    const auto& driver_0 = drivers[pair.driver_0];
    const auto& driver_1 = drivers[pair.driver_1];
    std::vector<double> offsets_0, offsets_1;
    for (const auto g0 : pair.grid_0)
      for (const auto g1 : pair.grid_1) {
        offsets_0.push_back(driver_0.grid[g0]);
        offsets_1.push_back(driver_1.grid[g1]);
      }
    add("pair " + std::to_string(p), static_cast<std::uint32_t>(offsets_0.size()),
        {{&driver_0, offsets_0}, {&driver_1, offsets_1}});
  }
}

}  // namespace vecto::application::corrections
