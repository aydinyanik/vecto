// GAME-041: the Game Preview's model (game_character_preview.hpp). The exported binary is loaded by
// the runtime core and posed exactly as the runtime check poses it (runtime/tools/src/conformance.cpp,
// conform()): the rest pose, then every whole frame of every Action, stateful constraints stepping
// forward from frame 0. A render vertex's drift is its distance from the same vertex in Vecto's own
// evaluation (the reference's cutout corners and mesh vertices, in character space).
#include "vecto/application/game_character_preview.hpp"

#include "vecto/application/game_character_bake.hpp"  // GAME-042: the crossfade plays the baked Actions
#include "vecto/application/game_character_conformance.hpp"  // GAME-042
#include "vecto/application/game_character_export.hpp"
#include "vecto/core/character_definition.hpp"  // PREVIEW-POLISH: the preview's Skin
#include "vecto/core/document.hpp"
#include "vecto/core/evaluator.hpp"
#include "vecto_runtime/character.hpp"
#include "vecto_runtime/constraint_stateful.hpp"
#include "vecto_runtime/instance.hpp"
#include "vecto_runtime_tools/conformance.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <iterator>
#include <map>
#include <stdexcept>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace vecto::application {

struct GameCharacterPreviewScenes final {
  std::unordered_set<std::string> owners;  // the character's nodes (ids)
  struct Kept final {
    std::shared_ptr<const core::EvaluatedScene> scene;
    core::AffineTransform world_to_character{};
  };
  std::map<std::pair<std::string, double>, Kept> frames;  // by Action name ("" at rest) and frame
};

namespace {

using vecto_runtime::Character;
using vecto_runtime::Instance;
using vecto_runtime::Pose;
using vecto_runtime::tools::Reference;
using vecto_runtime::tools::ReferencePose;

core::Rect unite(core::Rect a, core::Rect b) {
  if (a.empty()) return b;
  if (b.empty()) return a;
  const double left = std::min(a.x, b.x);
  const double top = std::min(a.y, b.y);
  const double right = std::max(a.x + a.width, b.x + b.width);
  const double bottom = std::max(a.y + a.height, b.y + b.height);
  return {left, top, right - left, bottom - top};
}

void collect_owners(const core::Document& document, const core::Uuid& node, std::unordered_set<std::string>& out) {
  out.insert(node.text());
  if (const auto* children = document.children_of(node))
    for (const auto& child : *children) collect_owners(document, child, out);
}

// The character's own items of an evaluated scene (they draw together: the atlas refuses a character
// whose cutouts interleave with others), on a board that covers them, as the atlas isolates a cutout.
std::shared_ptr<const core::EvaluatedScene> isolate(const core::EvaluatedScene& scene,
                                                    const std::unordered_set<std::string>& owners) {
  const auto& items = scene.items.view();
  std::size_t first = items.size();
  std::size_t end = 0;
  for (std::size_t i = 0; i < items.size(); ++i) {
    if (!owners.contains(items[i].owner.text())) continue;
    first = std::min(first, i);
    end = i + 1;
  }
  if (first >= end) return nullptr;
  auto isolated = std::make_shared<core::EvaluatedScene>(scene);
  isolated->paint_identity = std::make_shared<const std::uint8_t>(std::uint8_t{0});
  core::Rect bounds;
  for (auto i = first; i < end; ++i)
    bounds = unite(bounds, items[i].visual_bounds.empty() ? items[i].transformed_bounds : items[i].visual_bounds);
  isolated->items = std::vector<core::DrawItem>(items.begin() + std::ptrdiff_t(first), items.begin() + std::ptrdiff_t(end));
  for (auto& item : isolated->items.edit()) item.composite_scopes.clear();
  std::vector<core::EvaluatedPaintScope> scopes;
  for (const auto& scope : scene.paint_scopes) {
    if (scope.begin < first || scope.end > end || scope.begin == scope.end) continue;
    auto kept = scope;
    kept.begin -= first;
    kept.end -= first;
    bounds = unite(bounds, scope.visual_bounds);
    scopes.push_back(std::move(kept));
  }
  isolated->paint_scopes = std::move(scopes);
  if (bounds.empty()) return nullptr;
  // The renderer clips artwork to its board: the board is the character's own rectangle.
  const core::Rect rect{bounds.x - 1, bounds.y - 1, bounds.width + 2, bounds.height + 2};
  for (auto& board : isolated->artboards) {
    board.color.alpha = 0;
    board.transform = core::TransformIntent{};
    board.transform.position = {rect.x, rect.y};
    board.width = rect.width;
    board.height = rect.height;
    board.world_bounds = rect;
    board.world_quad = {core::Point{rect.x, rect.y}, core::Point{rect.x + rect.width, rect.y},
                        core::Point{rect.x + rect.width, rect.y + rect.height}, core::Point{rect.x, rect.y + rect.height}};
    board.seamless = core::ArtboardSeamless::off;
  }
  isolated->artboard_color.alpha = 0;
  isolated->artboard_bounds = rect;
  isolated->artboard_width = rect.width;
  isolated->artboard_height = rect.height;
  isolated->artboard_transform = core::TransformIntent{};
  isolated->artboard_transform.position = {rect.x, rect.y};
  isolated->full_redraw = true;
  return isolated;
}

vecto_runtime::Deformation runtime_mode(GameCharacterPreviewMode mode) {
  return mode == GameCharacterPreviewMode::corrections ? vecto_runtime::Deformation::corrections
                                                       : vecto_runtime::Deformation::live_mesh;
}

std::size_t mode_index(GameCharacterPreviewMode mode) { return mode == GameCharacterPreviewMode::corrections ? 1 : 0; }

}  // namespace

std::shared_ptr<GameCharacterPreviewScenes> collect_game_character_preview_scenes(GameCharacterSnapshot& snapshot) {
  auto scenes = std::make_shared<GameCharacterPreviewScenes>();
  if (snapshot.rest.document.contains_node(snapshot.root))
    collect_owners(snapshot.rest.document, snapshot.root, scenes->owners);
  snapshot.scene_sink = [scenes](const std::string& action, double frame, const core::EvaluatedScene& scene,
                                 const core::AffineTransform& world_to_character) {
    scenes->frames[{action, frame}] = {isolate(scene, scenes->owners), world_to_character};
  };
  return scenes;
}

struct GameCharacterPreview::Impl final {
  std::vector<std::uint8_t> binary;
  Character character;
  std::shared_ptr<const Reference> reference;
  std::shared_ptr<GameCharacterPreviewScenes> scenes;
  std::vector<GameCharacterPreviewMode> modes;
  std::vector<GameCharacterPreviewAction> actions;
  std::vector<GameCharacterPreviewPage> pages;
  double tolerance{};
  bool premultiplied{true};
  core::Rect rest_bounds{};
  bool stateful{};
  // The reference's rows matched to the runtime's slots (conform()).
  std::vector<std::uint32_t> slots;       // per reference.slots
  std::vector<std::uint32_t> mesh_slots;  // per reference.mesh_slots
  // Reference pose indices: the rest pose, then per Action its frames.
  std::size_t rest_pose{};
  std::vector<std::vector<std::size_t>> action_poses;
  // Per mode (live_mesh, corrections), per Action: each frame's largest drift.
  std::array<std::vector<std::vector<GameCharacterPreviewDrift>>, 2> drift;
  // UI thread: the instance and the pose last shown.
  std::unique_ptr<Instance> instance;
  Pose pose;
  struct Shown final {
    GameCharacterPreviewMode mode{};
    std::optional<std::size_t> action;
    std::uint32_t frame{};
  };
  std::optional<Shown> shown;
  // GAME-042: what Vecto's crossfade of a blend needs, the crossfade kept, and the blend's instance.
  std::shared_ptr<const GameCharacterPlan> plan;
  std::shared_ptr<const GameCharacterAtlas> atlas;
  std::optional<GameCharacterPreviewBlend> crossfade_blend;
  std::shared_ptr<const GameCharacterCrossfade> crossfade;
  std::unique_ptr<Instance> blend_instance;
  Pose blend_pose;
  struct BlendShown final {
    GameCharacterPreviewMode mode{};
    GameCharacterPreviewBlend blend;
    std::uint32_t frame{};
  };
  std::optional<BlendShown> blend_shown;

  // Poses `expected` on `runner` the way conform() does; `follows`: the previous pose was the
  // frame before of the same Action.
  void pose_reference(Instance& runner, Pose& out, const ReferencePose& expected, double step, bool follows) const {
    if (follows) runner.secondary_motion().advance(step);
    else runner.secondary_motion().reset();
    if (expected.action.empty()) runner.set_action_index(vecto_runtime::kNone);
    else (void)runner.set_action(expected.action);
    runner.set_frame(expected.frame);
    runner.reset_skins();
    runner.mixer().clear();
    runner.pose(out);
  }

  // Each vertex's distance from Vecto's position of it; negative where nothing is compared.
  GameCharacterPreviewDrift measure(const Pose& posed, const ReferencePose& expected, std::vector<float>* per_vertex) const {
    GameCharacterPreviewDrift largest;
    largest.frame = expected.frame;
    if (per_vertex) per_vertex->assign(posed.vertices().size(), -1.0F);
    const auto note = [&](std::uint32_t slot, std::uint32_t corner, std::uint32_t vertex, double x, double y) {
      if (vertex >= posed.vertices().size()) return;
      const auto& actual = posed.vertices()[vertex];
      const double drift = std::hypot(double(actual.x) - x, double(actual.y) - y);
      if (per_vertex) (*per_vertex)[vertex] = static_cast<float>(drift);
      if (!largest.measured || drift > largest.drift) {
        largest.drift = drift;
        largest.part = std::string(character.string(character.slot(slot).name));
        largest.vertex = corner;
        largest.measured = true;
      }
    };
    const auto mesh_kind = static_cast<std::uint32_t>(vecto_runtime::AttachmentKind::mesh);
    std::vector<std::uint32_t> first(character.slot_count(), vecto_runtime::kNone);
    for (const auto& draw : posed.draws())
      if (character.attachment(draw.attachment).kind != mesh_kind) first[draw.slot] = posed.indices()[draw.first_index];
    for (std::size_t row = 0; row < slots.size() && row < expected.corners.size(); ++row) {
      const auto& want = expected.corners[row];
      const auto vertex = first[slots[row]];
      if (!want || vertex == vecto_runtime::kNone) continue;
      for (std::uint32_t corner = 0; corner < 4; ++corner)
        note(slots[row], corner, vertex + corner, (*want)[corner * 2], (*want)[corner * 2 + 1]);
    }
    for (std::size_t row = 0; row < mesh_slots.size() && row < expected.vertices.size(); ++row) {
      const auto& want = expected.vertices[row];
      if (!want) continue;
      const vecto_runtime::DrawItem* drawn = nullptr;
      for (const auto& draw : posed.draws())
        if (draw.slot == mesh_slots[row] && character.attachment(draw.attachment).kind == mesh_kind) drawn = &draw;
      if (!drawn) continue;
      const auto mesh = character.mesh(character.attachment(drawn->attachment).data);
      if (want->size() != std::size_t(mesh.vertex_count) * 2) continue;
      std::uint32_t start = posed.indices()[drawn->first_index];
      for (std::uint32_t index = 0; index < drawn->index_count; ++index)
        start = std::min(start, posed.indices()[drawn->first_index + index]);
      for (std::uint32_t vertex = 0; vertex < mesh.vertex_count; ++vertex)
        note(mesh_slots[row], vertex, start + vertex, (*want)[vertex * 2], (*want)[vertex * 2 + 1]);
    }
    return largest;
  }

  double step_of(const std::string& action) const {
    const auto index = character.find_action(action);
    if (index == vecto_runtime::kNone) return 0;
    const double rate = character.action(index).frame_rate;
    return rate > 0 ? 1.0 / rate : 0;
  }

  // GAME-042 -----------------------------------------------------------------------------------------
  std::uint32_t runtime_action(std::size_t action) const { return character.find_action(actions.at(action).name); }

  // The blend's start, as game code starts it: `from` at once, `to` queued with the mix.
  void begin_blend(Instance& runner, GameCharacterPreviewMode mode, const GameCharacterPreviewBlend& blend) const {
    runner.set_deformation(runtime_mode(mode));
    runner.set_action_index(vecto_runtime::kNone);
    runner.reset_skins();
    runner.secondary_motion().reset();
    auto& mixer = runner.mixer();
    mixer.clear();
    (void)mixer.play(0, runtime_action(blend.from), 0.0);
    (void)mixer.queue(0, runtime_action(blend.to), blend.mix);
    mixer.events().clear();
  }

  // One game frame: the mixer and the stateful constraints advance by `step` seconds.
  void step_blend(Instance& runner, double step) const {
    runner.mixer().advance(step);
    runner.mixer().events().clear();
    if (stateful) runner.secondary_motion().advance(step);
  }

  // Vecto's pose of a blend frame, and where its picture is kept: `from`'s frame before the switch,
  // the kept crossfade inside it, `to`'s frame after it (whole frames at one frame rate only).
  struct Expected final {
    const ReferencePose* pose{};
    const GameCharacterPreviewScenes* scenes{};
  };
  Expected blend_expected(const GameCharacterPreviewBlend& blend, const GameCharacterPreviewTransition& span,
                          std::uint32_t frame) const {
    const auto& poses = reference->poses;
    const double at = frame;
    if (at < span.switch_frame - 1e-9) {
      if (frame >= action_poses[blend.from].size()) return {};
      return {&poses[action_poses[blend.from][frame]], scenes.get()};
    }
    if (at < span.crossfade_end - 1e-9) {
      if (!crossfade || !crossfade->reference || !crossfade_blend || !(*crossfade_blend == blend)) return {};
      for (const auto& pose : crossfade->reference->poses)
        if (pose.mix && pose.frame == at) return {&pose, crossfade->scenes.get()};
      return {};
    }
    const double into = at - span.switch_frame;
    const auto whole = static_cast<std::uint32_t>(std::llround(into));
    if (actions[blend.to].frame_rate != span.frame_rate || std::abs(into - whole) > 1e-9) return {};
    if (whole >= action_poses[blend.to].size()) return {};
    return {&poses[action_poses[blend.to][whole]], scenes.get()};
  }
};

GameCharacterPreview::GameCharacterPreview() : impl_(std::make_unique<Impl>()) {}
GameCharacterPreview::~GameCharacterPreview() = default;

std::shared_ptr<GameCharacterPreview> GameCharacterPreview::build(const GameCharacterExport& exported,
                                                                  std::shared_ptr<GameCharacterPreviewScenes> scenes,
                                                                  std::stop_token stop) {
  if (!exported.files || !exported.reference)
    throw std::runtime_error("The character could not be checked against the runtime, so it cannot be previewed.");
  std::shared_ptr<GameCharacterPreview> preview(new GameCharacterPreview());
  auto& self = *preview->impl_;
  self.binary = exported.files->binary;
  if (const auto status = Character::load(self.binary, self.character); !status.ok())
    throw std::runtime_error("The runtime rejects the exported character: " + status.message);
  self.reference = exported.reference;
  self.scenes = std::move(scenes);
  self.tolerance = exported.plan.settings.tolerance;
  // GAME-042: Vecto's crossfade of a blend reads the plan and the atlas's placement, never its pixels.
  self.plan = std::make_shared<const GameCharacterPlan>(exported.plan);
  {
    auto atlas = exported.atlas;
    atlas.rgba8.clear();
    for (auto& page : atlas.more_pages) page.rgba8.clear();
    for (auto& size : atlas.sizes)
      for (auto& page : size.pages) page.rgba8.clear();
    for (auto& region : atlas.regions) region.pixels.clear();
    self.atlas = std::make_shared<const GameCharacterAtlas>(std::move(atlas));
  }
  const auto& character = self.character;
  const auto info = character.info();
  self.premultiplied = info.alpha_mode == static_cast<std::uint32_t>(vecto_runtime::AlphaMode::premultiplied);
  const auto mode = static_cast<vecto_runtime::ExportMode>(info.export_mode);
  if (mode != vecto_runtime::ExportMode::corrections) self.modes.push_back(GameCharacterPreviewMode::live_mesh);
  if (mode == vecto_runtime::ExportMode::corrections || mode == vecto_runtime::ExportMode::both)
    self.modes.push_back(GameCharacterPreviewMode::corrections);
  self.rest_bounds = exported.atlas.rest_bounds;
  self.pages.push_back({exported.atlas.width, exported.atlas.height,
                        std::make_shared<const std::vector<std::uint8_t>>(exported.atlas.rgba8)});
  for (const auto& page : exported.atlas.more_pages)  // GAME-044: the main Size's further pages
    self.pages.push_back({page.width, page.height, std::make_shared<const std::vector<std::uint8_t>>(page.rgba8)});
  for (std::uint32_t index = 0; index < character.constraint_count(); ++index)
    self.stateful = self.stateful || vecto_runtime::is_stateful_constraint(character.constraint(index).kind);

  // The reference's rows matched to the runtime's slots by id, as conform() does.
  std::unordered_map<std::string_view, std::uint32_t> slot_index;
  for (std::uint32_t index = 0; index < character.slot_count(); ++index)
    slot_index.emplace(character.string(character.slot(index).id), index);
  const auto& reference = *self.reference;
  for (const auto* rows : {&reference.slots, &reference.mesh_slots}) {
    auto& out = rows == &reference.slots ? self.slots : self.mesh_slots;
    for (const auto& id : *rows) {
      const auto found = slot_index.find(id);
      if (found == slot_index.end()) throw std::runtime_error("The exported character has no slot " + id + ".");
      out.push_back(found->second);
    }
  }

  // The Actions in the reference's order, and where each frame's pose is.
  for (std::size_t index = 0; index < reference.poses.size(); ++index) {
    const auto& pose = reference.poses[index];
    if (pose.mix || pose.skin) continue;
    if (pose.action.empty()) {
      self.rest_pose = index;
      continue;
    }
    auto found = std::ranges::find(self.actions, pose.action, &GameCharacterPreviewAction::name);
    if (found == self.actions.end()) {
      GameCharacterPreviewAction action;
      action.name = pose.action;
      if (const auto runtime = character.find_action(pose.action); runtime != vecto_runtime::kNone) {
        action.frame_rate = character.action(runtime).frame_rate;
        action.loop = character.action(runtime).loop != 0;
      }
      self.actions.push_back(std::move(action));
      self.action_poses.emplace_back();
      found = std::prev(self.actions.end());
    }
    const auto position = static_cast<std::size_t>(found - self.actions.begin());
    self.action_poses[position].push_back(index);
    found->frames = static_cast<std::uint32_t>(self.action_poses[position].size());
  }

  // Every frame of every Action in each data set, stepping as the runtime check does.
  for (const auto preview_mode : self.modes) {
    Instance runner(character);
    runner.set_deformation(runtime_mode(preview_mode));
    Pose posed;
    auto& drift = self.drift[mode_index(preview_mode)];
    drift.assign(self.actions.size(), {});
    for (std::size_t action = 0; action < self.actions.size(); ++action) {
      const double step = self.step_of(self.actions[action].name);
      for (std::size_t frame = 0; frame < self.action_poses[action].size(); ++frame) {
        if (stop.stop_requested()) throw std::runtime_error("Export cancelled");
        const auto& expected = reference.poses[self.action_poses[action][frame]];
        self.pose_reference(runner, posed, expected, step, frame > 0);
        drift[action].push_back(self.measure(posed, expected, nullptr));
      }
    }
  }
  return preview;
}

const std::vector<GameCharacterPreviewMode>& GameCharacterPreview::modes() const noexcept { return impl_->modes; }
bool GameCharacterPreview::has_mode(GameCharacterPreviewMode mode) const noexcept {
  return std::ranges::find(impl_->modes, mode) != impl_->modes.end();
}
const std::vector<GameCharacterPreviewAction>& GameCharacterPreview::actions() const noexcept { return impl_->actions; }
double GameCharacterPreview::tolerance() const noexcept { return impl_->tolerance; }
bool GameCharacterPreview::premultiplied() const noexcept { return impl_->premultiplied; }
const std::vector<GameCharacterPreviewPage>& GameCharacterPreview::pages() const noexcept { return impl_->pages; }
core::Rect GameCharacterPreview::rest_bounds() const noexcept { return impl_->rest_bounds; }

const std::vector<GameCharacterPreviewDrift>& GameCharacterPreview::frame_drift(GameCharacterPreviewMode mode,
                                                                                std::size_t action) const {
  return impl_->drift[mode_index(mode)].at(action);
}

GameCharacterPreviewDrift GameCharacterPreview::action_drift(GameCharacterPreviewMode mode, std::size_t action) const {
  GameCharacterPreviewDrift worst;
  for (const auto& frame : frame_drift(mode, action))
    if (frame.measured && (!worst.measured || frame.drift > worst.drift)) worst = frame;
  return worst;
}

GameCharacterPreviewPicture GameCharacterPreview::picture(GameCharacterPreviewMode mode, std::optional<std::size_t> action,
                                                          std::uint32_t frame) {
  auto& self = *impl_;
  const auto& reference = *self.reference;
  if (action && *action >= self.actions.size()) action.reset();
  if (action) frame = std::min(frame, self.actions[*action].frames - 1);
  else frame = 0;
  const auto pose_index = [&](std::uint32_t at) { return action ? self.action_poses[*action][at] : self.rest_pose; };
  const bool same = self.shown && self.shown->mode == mode && self.shown->action == action;
  if (!(same && self.shown->frame == frame)) {
    if (!self.instance) self.instance = std::make_unique<Instance>(self.character);
    auto& runner = *self.instance;
    runner.set_deformation(runtime_mode(mode));
    const double step = action ? self.step_of(self.actions[*action].name) : 0;
    // Stateful constraints step from the frame shown before when going forward, else from frame 0.
    std::uint32_t start = frame;
    if (self.stateful && action) start = same && self.shown->frame < frame ? self.shown->frame + 1 : 0;
    for (auto at = start; at <= frame; ++at) {
      const bool follows = self.stateful && action && at > 0;
      self.pose_reference(runner, self.pose, reference.poses[pose_index(at)], step, follows);
    }
    self.shown = Impl::Shown{mode, action, frame};
  }
  GameCharacterPreviewPicture picture;
  const auto& expected = reference.poses[pose_index(frame)];
  picture.largest = self.measure(self.pose, expected, &picture.drift);
  picture.vertices.reserve(self.pose.vertices().size() * 8);
  for (const auto& vertex : self.pose.vertices())
    picture.vertices.insert(picture.vertices.end(),
                            {vertex.x, vertex.y, vertex.u, vertex.v, vertex.r, vertex.g, vertex.b, vertex.a});
  picture.indices.assign(self.pose.indices().begin(), self.pose.indices().end());
  for (const auto& draw : self.pose.draws())
    picture.draws.push_back({draw.page, static_cast<std::uint32_t>(draw.blend), draw.first_index, draw.index_count});
  if (self.scenes) {
    const auto kept = self.scenes->frames.find({expected.action, expected.frame});
    if (kept != self.scenes->frames.end()) {
      picture.scene = kept->second.scene;
      picture.world_to_character = kept->second.world_to_character;
    }
  }
  return picture;
}

// GAME-042 ---------------------------------------------------------------------------------------------

const GameCharacterPlan& GameCharacterPreview::plan() const noexcept { return *impl_->plan; }
const GameCharacterAtlas& GameCharacterPreview::atlas() const noexcept { return *impl_->atlas; }

GameCharacterPreviewTransition GameCharacterPreview::transition(const GameCharacterPreviewBlend& blend) const {
  const auto& self = *impl_;
  GameCharacterPreviewTransition span;
  if (blend.from >= self.actions.size() || blend.to >= self.actions.size()) return span;
  const auto from_index = self.runtime_action(blend.from);
  const auto to_index = self.runtime_action(blend.to);
  if (from_index == vecto_runtime::kNone || to_index == vecto_runtime::kNone) return span;
  const auto from = self.character.action(from_index);
  const auto to = self.character.action(to_index);
  span.frame_rate = from.frame_rate > 0 ? from.frame_rate : 24;
  span.switch_frame = from.duration;
  span.crossfade_end = from.duration + std::max(0.0, blend.mix) * span.frame_rate;
  span.loop = to.loop != 0;
  // In double: the file's rates and durations are floats, and 12.0F / 30.0F * 30 is not 12.
  const double to_rate = to.frame_rate;
  const double to_frames = to_rate <= 0                    ? 0
                           : to_rate == span.frame_rate ? double(to.duration)
                                                        : double(to.duration) / to_rate * span.frame_rate;
  // One cycle of each; a `to` that does not loop also shows its last frame.
  const double length = std::ceil(double(from.duration) + to_frames - 1e-6) + (span.loop ? 0 : 1);
  span.frames = static_cast<std::uint32_t>(std::max(1.0, length));
  return span;
}

double GameCharacterPreview::blend_share(const GameCharacterPreviewBlend& blend, double frame) const {
  const auto span = transition(blend);
  if (frame < span.switch_frame - 1e-9) return 0;
  if (!(blend.mix > 0)) return 1;
  const double x = std::clamp((frame - span.switch_frame) / span.frame_rate / blend.mix, 0.0, 1.0);
  return x * x * (3.0 - 2.0 * x);  // the mixer's crossfade (runtime/core/src/mixer.cpp, smoothstep)
}

void GameCharacterPreview::set_crossfade_reference(const GameCharacterPreviewBlend& blend,
                                                   std::shared_ptr<const GameCharacterCrossfade> crossfade) {
  impl_->crossfade_blend = blend;
  impl_->crossfade = std::move(crossfade);
}

std::shared_ptr<const GameCharacterCrossfade> GameCharacterPreview::crossfade_reference(
    const GameCharacterPreviewBlend& blend) const {
  if (!impl_->crossfade_blend || !(*impl_->crossfade_blend == blend)) return nullptr;
  return impl_->crossfade;
}

GameCharacterPreviewPicture GameCharacterPreview::blend_picture(GameCharacterPreviewMode mode,
                                                                const GameCharacterPreviewBlend& blend,
                                                                std::uint32_t frame) {
  auto& self = *impl_;
  const auto span = transition(blend);
  frame = std::min(frame, span.frames - 1);
  if (!self.blend_instance) self.blend_instance = std::make_unique<Instance>(self.character);
  auto& runner = *self.blend_instance;
  const double step = 1.0 / span.frame_rate;
  const bool same = self.blend_shown && self.blend_shown->mode == mode && self.blend_shown->blend == blend;
  // Forward from the frame shown before, else from frame 0, one game frame at a time.
  std::uint32_t at = 0;
  if (same && self.blend_shown->frame <= frame) {
    at = self.blend_shown->frame;
  } else {
    self.begin_blend(runner, mode, blend);
    runner.pose(self.blend_pose);
  }
  for (; at < frame; ++at) {
    self.step_blend(runner, step);
    // Stateful constraints follow every frame's pose; otherwise only the frame shown is posed.
    if (self.stateful || at + 1 == frame) runner.pose(self.blend_pose);
  }
  self.blend_shown = Impl::BlendShown{mode, blend, frame};
  GameCharacterPreviewPicture picture;
  picture.blend_share = blend_share(blend, frame);
  picture.crossfade = frame >= span.switch_frame - 1e-9 && frame < span.crossfade_end - 1e-9;
  const auto expected = self.blend_expected(blend, span, frame);
  if (expected.pose) picture.largest = self.measure(self.blend_pose, *expected.pose, &picture.drift);
  else picture.drift.assign(self.blend_pose.vertices().size(), -1.0F);
  picture.largest.frame = frame;  // the blend's frame, not the Action's
  picture.vertices.reserve(self.blend_pose.vertices().size() * 8);
  for (const auto& vertex : self.blend_pose.vertices())
    picture.vertices.insert(picture.vertices.end(),
                            {vertex.x, vertex.y, vertex.u, vertex.v, vertex.r, vertex.g, vertex.b, vertex.a});
  picture.indices.assign(self.blend_pose.indices().begin(), self.blend_pose.indices().end());
  for (const auto& draw : self.blend_pose.draws())
    picture.draws.push_back({draw.page, static_cast<std::uint32_t>(draw.blend), draw.first_index, draw.index_count});
  if (expected.pose && expected.scenes) {
    const auto kept = expected.scenes->frames.find({expected.pose->action, expected.pose->frame});
    if (kept != expected.scenes->frames.end()) {
      picture.scene = kept->second.scene;
      picture.world_to_character = kept->second.world_to_character;
    }
  }
  return picture;
}

std::shared_ptr<const GameCharacterCrossfade> build_game_character_crossfade(GameCharacterSnapshot snapshot,
                                                                             const GameCharacterPreview& preview,
                                                                             const GameCharacterPreviewBlend& blend,
                                                                             std::stop_token stop) {
  if (!(blend.mix > 0) || blend.from >= preview.actions().size() || blend.to >= preview.actions().size())
    return nullptr;
  auto crossfade = std::make_shared<GameCharacterCrossfade>();
  crossfade->scenes = collect_game_character_preview_scenes(snapshot);
  try {
    // The bake passes the export ran, so the crossfade plays what the file holds (layers merged
    // into each Action, baked tags off); the preview keeps the exported plan.
    (void)bake_game_character(snapshot, preview.plan(), stop);
    crossfade->reference = std::make_shared<const Reference>(game_character_queue_reference(
        snapshot, preview.plan(), preview.atlas(), preview.actions()[blend.from].name,
        preview.actions()[blend.to].name, blend.mix, stop));
  } catch (const std::exception& error) {
    if (stop.stop_requested()) return nullptr;
    crossfade->reference.reset();
    crossfade->failure = error.what();
  }
  if (stop.stop_requested()) return nullptr;
  return crossfade;
}

void set_game_character_preview_skin(GameCharacterSnapshot& snapshot, const core::Uuid& skin) {
  (void)snapshot.source.characters.set_active_skin(snapshot.root, skin);
  (void)snapshot.rest.document.characters.set_active_skin(snapshot.root, skin);
}

}  // namespace vecto::application
