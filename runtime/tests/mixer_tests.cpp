// GAME-030: the mixer's rules (runtime/spec/format.md section 12) on the sample character
// runtime/samples/cutout_minimal.vchar.json: walk (24 fps, 24 frames, loops; root
// translate_x 100 -> 148, body rotate -90 -> -80 -> -90, body stretch 1 -> 1.25 -> 1, head
// attachment head / head_blink at frames 10 to 14) and idle (12 fps, 12 frames, one-shot;
// body rotate -90, then -85 from frame 6, step keys).

#include "check.hpp"
#include "vecto_runtime/instance.hpp"
#include "vecto_runtime/mixer.hpp"
#include "vecto_runtime_tools/character_data.hpp"

#include <cmath>
#include <string>
#include <vector>

namespace {

using namespace vecto_runtime;

constexpr double kTolerance = 1e-4;
constexpr double kPi = 3.14159265358979323846;
constexpr std::uint32_t kRoot = 0;
constexpr std::uint32_t kBody = 1;
constexpr std::uint32_t kHead = 3;
constexpr std::uint32_t kHeadSlot = 2;

double smoothstep(double x) {
  return x * x * (3.0 - 2.0 * x);
}

// World rotation of a node in degrees.
double angle(const Pose& pose, std::uint32_t node) {
  const Affine& world = pose.world()[node];
  return std::atan2(static_cast<double>(world.b), static_cast<double>(world.a)) * 180.0 / kPi;
}

double distance(const Pose& pose, std::uint32_t a, std::uint32_t b) {
  const double dx = static_cast<double>(pose.world()[a].tx) - pose.world()[b].tx;
  const double dy = static_cast<double>(pose.world()[a].ty) - pose.world()[b].ty;
  return std::sqrt(dx * dx + dy * dy);
}

double walk_root_x(double frame) {
  return 100.0 + 2.0 * frame;
}

double walk_body_rotate(double frame) {
  return frame <= 12.0 ? -90.0 + 10.0 * frame / 12.0 : -80.0 - 10.0 * (frame - 12.0) / 12.0;
}

// Attachment shown by a slot, or kNone when it draws nothing.
std::uint32_t shown(const Pose& pose, std::uint32_t slot) {
  for (const DrawItem& draw : pose.draws()) {
    if (draw.slot == slot) {
      return draw.attachment;
    }
  }
  return kNone;
}

bool same_pose(const Pose& a, const Pose& b) {
  if (a.world().size() != b.world().size() || a.vertices().size() != b.vertices().size()) {
    return false;
  }
  for (std::size_t index = 0; index < a.world().size(); ++index) {
    const Affine& x = a.world()[index];
    const Affine& y = b.world()[index];
    if (x.a != y.a || x.b != y.b || x.c != y.c || x.d != y.d || x.tx != y.tx || x.ty != y.ty) {
      return false;
    }
  }
  for (std::size_t index = 0; index < a.vertices().size(); ++index) {
    const Vertex& x = a.vertices()[index];
    const Vertex& y = b.vertices()[index];
    if (x.x != y.x || x.y != y.y || x.r != y.r || x.a != y.a) {
      return false;
    }
  }
  return true;
}

// One track, weight 1, no crossfade gives the single-action pose bit for bit.
void single_track_matches_action(const Character& character) {
  Instance single(character);
  Instance mixed(character);
  Pose expected;
  Pose actual;
  VR_CHECK(single.set_action("walk"));
  VR_CHECK(mixed.mixer().play(0, "walk", 0.0));
  for (int step = 0; step < 40; ++step) {
    single.advance(1.0 / 30.0);
    mixed.mixer().advance(1.0 / 30.0);
    single.pose(expected);
    mixed.pose(actual);
    VR_CHECK(same_pose(expected, actual));
  }
  VR_CHECK_NEAR(mixed.mixer().track_frame(0), single.frame(), 1e-9);
  VR_CHECK(mixed.mixer().active());
  mixed.mixer().clear();
  VR_CHECK(!mixed.mixer().active());
}

// walk -> idle over 0.5 s: smoothstep weight, both sides keep playing, a channel only
// one side has crossfades with the setup value, and the outgoing side is dropped at the end.
void crossfade(const Character& character) {
  Instance instance(character);
  Pose pose;
  Mixer& mixer = instance.mixer();
  VR_CHECK(mixer.play(0, "walk"));
  mixer.advance(0.25);  // walk at frame 6
  VR_CHECK(mixer.play(0, "idle", 0.5));
  instance.pose(pose);
  VR_CHECK_NEAR(pose.world()[kRoot].tx, walk_root_x(6), kTolerance);  // no pop at the start
  VR_CHECK_NEAR(angle(pose, kBody), walk_body_rotate(6), kTolerance);

  mixer.advance(0.1);  // walk frame 8.4, idle frame 1.2, x = smoothstep(0.2)
  instance.pose(pose);
  const double x = smoothstep(0.2);
  VR_CHECK_NEAR(pose.world()[kRoot].tx, (1 - x) * walk_root_x(8.4) + x * 100.0, kTolerance);
  VR_CHECK_NEAR(angle(pose, kBody), (1 - x) * walk_body_rotate(8.4) + x * -90.0, kTolerance);
  VR_CHECK(mixer.track_action(0) == character.find_action("idle"));

  mixer.advance(0.45);  // past the mix: idle alone at frame 6.6 (-85)
  instance.pose(pose);
  VR_CHECK_NEAR(pose.world()[kRoot].tx, 100.0, kTolerance);
  VR_CHECK_NEAR(angle(pose, kBody), -85.0, kTolerance);
}

// The crossfade table: the pair's time, otherwise the default; kTableMix looks it up.
void crossfade_table(const Character& character) {
  Instance instance(character);
  Mixer& mixer = instance.mixer();
  const std::uint32_t walk = character.find_action("walk");
  const std::uint32_t idle = character.find_action("idle");
  VR_CHECK(mixer.mix_time(walk, idle) == 0.0);
  mixer.set_default_mix(0.1);
  VR_CHECK(mixer.set_mix("walk", "idle", 0.4));
  VR_CHECK(!mixer.set_mix("walk", "nothing", 0.4));
  VR_CHECK(mixer.mix_time(walk, idle) == 0.4);
  VR_CHECK(mixer.mix_time(idle, walk) == 0.1);

  Pose pose;
  VR_CHECK(mixer.play(0, "walk"));  // kNone -> walk: the default 0.1 s fade in from setup
  mixer.advance(0.2);
  VR_CHECK(mixer.play(0, "idle"));  // walk -> idle: 0.4 s
  mixer.advance(0.2);
  instance.pose(pose);
  const double x = smoothstep(0.5);
  VR_CHECK_NEAR(pose.world()[kRoot].tx, (1 - x) * walk_root_x(9.6) + x * 100.0, kTolerance);
  mixer.set_mix(walk, idle, -1);  // removes the pair
  VR_CHECK(mixer.mix_time(walk, idle) == 0.1);
}

// Rotation mixes as a plain number: 170 and -170 halfway give 0, not 180.
void rotation_is_a_plain_number(const Character& source) {
  tools::CharacterData data = tools::decode_character(source);
  for (const auto& [name, value] : {std::pair{"turn_a", 170.0f}, std::pair{"turn_b", -170.0f}}) {
    ActionRecord action{};
    action.id = data.intern(std::string(name) + "-id");
    action.name = data.intern(name);
    action.frame_rate = 24;
    action.duration = 12;
    action.root_motion_node = kNone;
    action.first_track = static_cast<std::uint32_t>(data.tracks.size());
    action.track_count = 1;
    action.first_event_key = static_cast<std::uint32_t>(data.event_keys.size());
    data.actions.push_back(action);
    data.tracks.push_back(TrackRecord{static_cast<std::uint32_t>(TargetKind::node), kBody,
                                      static_cast<std::uint32_t>(Channel::rotate),
                                      static_cast<std::uint32_t>(data.keys.size()), 1});
    data.keys.push_back(KeyRecord{0, value, static_cast<std::uint32_t>(Interpolation::linear), 0, 0, 0, 0});
  }
  const std::vector<std::uint8_t> bytes = tools::encode_binary(data);
  Character character;
  VR_CHECK(Character::load(bytes, character).ok());
  Instance instance(character);
  Pose pose;
  VR_CHECK(instance.mixer().play(0, "turn_a"));
  VR_CHECK(instance.mixer().play(0, "turn_b", 1.0));
  instance.mixer().advance(0.5);
  instance.pose(pose);
  VR_CHECK_NEAR(angle(pose, kBody), 0.0, kTolerance);
}

// Attachment (and visible) switch to the side with at least half the weight: the
// incoming side wins at exactly half.
void step_channels_in_a_mix(const Character& character) {
  Instance instance(character);
  Pose pose;
  Mixer& mixer = instance.mixer();
  const std::uint32_t head = character.slot(kHeadSlot).attachment;
  const std::uint32_t blink = head + 1;  // attachments: body, arm, head, head_blink
  VR_CHECK(mixer.play(0, "walk"));
  mixer.set_track_time(0, 11.0 / 24.0);  // walk shows head_blink from frame 10 to 14
  instance.pose(pose);
  VR_CHECK(shown(pose, kHeadSlot) == blink);
  VR_CHECK(mixer.play(0, "idle", 0.1));  // idle has no attachment track: setup "head"
  mixer.advance(0.04);                   // x = smoothstep(0.4) < 0.5
  instance.pose(pose);
  VR_CHECK(shown(pose, kHeadSlot) == blink);
  mixer.advance(0.02);  // x = smoothstep(0.6) > 0.5; walk still shows head_blink
  instance.pose(pose);
  VR_CHECK(shown(pose, kHeadSlot) == head);

  // A step value under a track weight switches at weight 0.5.
  Instance weighted(character);
  VR_CHECK(weighted.mixer().play(1, "walk"));
  weighted.mixer().set_track_time(1, 11.0 / 24.0);
  weighted.mixer().set_track_weight(1, 0.49);
  weighted.pose(pose);
  VR_CHECK(shown(pose, kHeadSlot) == head);
  weighted.mixer().set_track_weight(1, 0.5);
  weighted.pose(pose);
  VR_CHECK(shown(pose, kHeadSlot) == blink);
}

// Queued actions start where the one before ends and carry the time past the end.
void queue(const Character& character) {
  Instance instance(character);
  Mixer& mixer = instance.mixer();
  const std::uint32_t walk = character.find_action("walk");
  const std::uint32_t idle = character.find_action("idle");
  VR_CHECK(mixer.queue(0, "idle"));  // empty track: starts at once
  VR_CHECK(mixer.track_action(0) == idle);
  VR_CHECK(mixer.queue(0, "walk", 0.0));
  VR_CHECK(mixer.track_queue_size(0) == 1);
  mixer.advance(0.9);
  VR_CHECK(mixer.track_action(0) == idle);
  mixer.advance(0.2);  // idle (1 s) ended 0.1 s ago
  VR_CHECK(mixer.track_action(0) == walk);
  VR_CHECK_NEAR(mixer.track_time(0), 0.1, 1e-9);
  VR_CHECK(mixer.track_queue_size(0) == 0);

  // A looping action hands over at the end of its current cycle.
  VR_CHECK(mixer.queue(0, "idle", 0.0));
  mixer.advance(0.85);  // walk at 0.95 s
  VR_CHECK(mixer.track_action(0) == walk);
  mixer.advance(0.1);  // cycle ends at 1 s
  VR_CHECK(mixer.track_action(0) == idle);
  VR_CHECK_NEAR(mixer.track_time(0), 0.05, 1e-9);

  // play() clears the queue.
  VR_CHECK(mixer.queue(0, "walk"));
  VR_CHECK(mixer.play(0, "idle", 0.0));
  VR_CHECK(mixer.track_queue_size(0) == 0);
}

// Loop follows the action, can be overridden per track; time scale scales advance.
void loop_and_time_scale(const Character& character) {
  Instance instance(character);
  Pose pose;
  Mixer& mixer = instance.mixer();
  VR_CHECK(mixer.play(0, "walk"));
  VR_CHECK(mixer.track_loop(0));
  mixer.advance(1.25);  // frame 30 wraps to 6
  instance.pose(pose);
  VR_CHECK_NEAR(pose.world()[kRoot].tx, walk_root_x(6), kTolerance);
  mixer.set_track_loop(0, false);
  instance.pose(pose);  // frame 30 clamps to 24
  VR_CHECK_NEAR(pose.world()[kRoot].tx, walk_root_x(24), kTolerance);

  VR_CHECK(mixer.play(0, "walk"));
  mixer.set_track_time_scale(0, 2.0);
  mixer.advance(0.25);
  VR_CHECK_NEAR(mixer.track_time(0), 0.5, 1e-12);
  mixer.set_track_time_scale(0, -1.0);
  mixer.advance(0.25);
  VR_CHECK_NEAR(mixer.track_time(0), 0.25, 1e-12);
}

// A track's weight mixes it over what lies under it (the setup pose for track 0).
void weights(const Character& character) {
  Instance instance(character);
  Pose pose;
  Mixer& mixer = instance.mixer();
  VR_CHECK(mixer.play(0, "walk"));
  mixer.set_track_time(0, 0.5);  // frame 12
  mixer.set_track_weight(0, 0.5);
  instance.pose(pose);
  VR_CHECK_NEAR(pose.world()[kRoot].tx, 0.5 * 100.0 + 0.5 * walk_root_x(12), kTolerance);
  VR_CHECK_NEAR(angle(pose, kBody), 0.5 * -90.0 + 0.5 * -80.0, kTolerance);

  // Track 1 over track 0, half weight: idle's -90 halfway to walk's -80.
  mixer.set_track_weight(0, 1.0);
  VR_CHECK(mixer.play(0, "idle"));
  VR_CHECK(mixer.play(1, "walk"));
  mixer.set_track_time(1, 0.5);
  mixer.set_track_weight(1, 0.5);
  instance.pose(pose);
  VR_CHECK_NEAR(angle(pose, kBody), -85.0, kTolerance);
  mixer.set_track_weight(1, 0.0);
  instance.pose(pose);
  VR_CHECK_NEAR(angle(pose, kBody), -90.0, kTolerance);
}

// An additive track adds each value's offset from its first key, times the weight, to
// translate and rotate; scale and stretch multiply by their ratio to the first key
// (D12): u * (1 + w * (s / r - 1)). Colors and step values are left alone.
void additive(const Character& character) {
  Instance instance(character);
  Pose pose;
  Mixer& mixer = instance.mixer();
  VR_CHECK(mixer.play(0, "idle"));  // body -90
  VR_CHECK(mixer.play(1, "walk"));
  mixer.set_track_additive(1, true);
  mixer.set_track_time(1, 0.5);  // walk frame 12: root +24, body +10, stretch 1.25
  instance.pose(pose);
  VR_CHECK_NEAR(angle(pose, kBody), -80.0, kTolerance);
  VR_CHECK_NEAR(pose.world()[kRoot].tx, 124.0, kTolerance);
  VR_CHECK_NEAR(distance(pose, kHead, kBody), 50.0, kTolerance);  // stretch 1 * 1.25 / 1
  mixer.set_track_weight(1, 0.5);
  instance.pose(pose);
  VR_CHECK_NEAR(angle(pose, kBody), -85.0, kTolerance);
  VR_CHECK_NEAR(pose.world()[kRoot].tx, 112.0, kTolerance);
  VR_CHECK_NEAR(distance(pose, kHead, kBody), 45.0, kTolerance);  // stretch 1 * (1 + 0.5 * 0.25)

  // Clearing the additive track fades it out over 0.2 s.
  mixer.set_track_weight(1, 1.0);
  mixer.clear_track(1, 0.2);
  mixer.advance(0.1);  // walk frame 14.4 (+8, after the peak), x = 0.5 towards nothing
  instance.pose(pose);
  VR_CHECK_NEAR(angle(pose, kBody), -90.0 + 0.5 * (walk_body_rotate(14.4) + 90.0), kTolerance);
  mixer.advance(0.1);
  instance.pose(pose);
  VR_CHECK_NEAR(angle(pose, kBody), -90.0, kTolerance);
  VR_CHECK(mixer.track_action(1) == kNone);
}

// play() with a mix on an empty track fades in from what lies under it.
void fade_in_on_empty_track(const Character& character) {
  Instance instance(character);
  Pose pose;
  Mixer& mixer = instance.mixer();
  VR_CHECK(mixer.play(0, "idle"));
  VR_CHECK(mixer.play(1, "walk", 0.2));
  mixer.set_track_time(1, 0.5);
  mixer.advance(0.1);  // walk frame 14.4, x = 0.5
  instance.pose(pose);
  VR_CHECK_NEAR(angle(pose, kBody), 0.5 * -90.0 + 0.5 * walk_body_rotate(14.4), kTolerance);
}

// Driven mode: the caller gives (action, time, weight, additive) and the mixer only
// evaluates; it takes over from the tracks until cleared.
void driven(const Character& character) {
  Instance single(character);
  Instance instance(character);
  Pose expected;
  Pose pose;
  VR_CHECK(single.set_action("walk"));
  single.set_time(0.5);
  single.pose(expected);
  VR_CHECK(instance.mixer().play(0, "idle"));
  const DrivenLayer walk{character.find_action("walk"), 0.5, 1.0, false};
  instance.mixer().set_driven({&walk, 1});
  VR_CHECK(instance.mixer().driven());
  instance.pose(pose);
  VR_CHECK(same_pose(expected, pose));
  instance.mixer().advance(10.0);  // driven layers do not move with advance
  instance.pose(pose);
  VR_CHECK(same_pose(expected, pose));

  const DrivenLayer layers[2] = {{character.find_action("idle"), 0.0, 1.0, false},
                                 {character.find_action("walk"), 0.5, 1.0, true}};
  instance.mixer().set_driven(layers);
  instance.pose(pose);
  VR_CHECK_NEAR(angle(pose, kBody), -80.0, kTolerance);
  instance.mixer().clear_driven();
  VR_CHECK(!instance.mixer().driven());
  VR_CHECK(instance.mixer().track_action(0) == character.find_action("idle"));
}

void rejects_unknown(const Character& character) {
  Instance instance(character);
  VR_CHECK(!instance.mixer().play(0, "nothing"));
  VR_CHECK(!instance.mixer().play(kMaxTracks, "walk"));
  VR_CHECK(!instance.mixer().queue(0, "nothing"));
  VR_CHECK(!instance.mixer().active());
}

}  // namespace

int main(int argc, char** argv) {
  if (argc != 2) {
    std::fprintf(stderr, "usage: vecto_runtime_mixer_tests <samples directory>\n");
    return 2;
  }
  std::vector<std::uint8_t> bytes;
  Character character;
  std::string error;
  if (!tools::load_any(std::string(argv[1]) + "/cutout_minimal.vchar.json", bytes, character, error)) {
    std::fprintf(stderr, "%s\n", error.c_str());
    return 1;
  }
  single_track_matches_action(character);
  crossfade(character);
  crossfade_table(character);
  rotation_is_a_plain_number(character);
  step_channels_in_a_mix(character);
  queue(character);
  loop_and_time_scale(character);
  weights(character);
  additive(character);
  fade_in_on_empty_track(character);
  driven(character);
  rejects_unknown(character);
  return vecto_runtime::test::finish("mixer");
}
