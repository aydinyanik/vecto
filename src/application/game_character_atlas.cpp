// GAME-004: rest-pose rasterization of each cutout alone, by the route Lottie's static
// effect rasters use (lottie_appearance.cpp convert_appearance): the Final scene of the
// rest document, restricted to the cutout's draw items and the paint scopes inside them,
// rendered by the production OutputRenderer through the injected rasterizer. Then trim,
// pack, extrude and place each image in its node's space.
#include "vecto/application/game_character_export.hpp"

#include "vecto/application/game_character_mesh.hpp"  // GAME-010
#include "vecto/application/game_character_pages.hpp"  // GAME-044
#include "vecto/application/game_character_sequence.hpp"  // GAME-033
#include "vecto/application/game_character_draw_order.hpp"  // GAME-035
#include "vecto/core/document.hpp"
#include "vecto/core/document_algorithms.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <unordered_map>
#include <utility>

namespace vecto::application {
namespace {
using core::AffineTransform;
using core::Rect;
using Status = GameCharacterStatus;

constexpr double kMaximumPartPixels = 16.0 * 1024 * 1024;

Rect unite(const Rect& a, const Rect& b) {
  if (a.empty()) return b;
  if (b.empty()) return a;
  const double x = std::min(a.x, b.x), y = std::min(a.y, b.y);
  return {x, y, std::max(a.x + a.width, b.x + b.width) - x, std::max(a.y + a.height, b.y + b.height) - y};
}

Rect bounds_through(const AffineTransform& map, const Rect& rect) {
  const std::array corners{core::Point{rect.x, rect.y}, core::Point{rect.x + rect.width, rect.y},
                           core::Point{rect.x, rect.y + rect.height},
                           core::Point{rect.x + rect.width, rect.y + rect.height}};
  constexpr double kFar = std::numeric_limits<double>::infinity();
  double left = kFar, top = kFar, right = -kFar, bottom = -kFar;
  for (const auto& corner : corners) {
    const auto p = core::transform_point(map, corner);
    left = std::min(left, p.x);
    top = std::min(top, p.y);
    right = std::max(right, p.x);
    bottom = std::max(bottom, p.y);
  }
  return {left, top, right - left, bottom - top};
}

AffineTransform translation(core::Point offset) { return {1, 0, 0, 1, offset.x, offset.y}; }

// A node's runtime frame in document world space: its Vecto frame moved to its pivot.
std::optional<AffineTransform> node_frame(const core::Document& document, const GameCharacterNode& node) {
  const auto world = document.world_matrix(node.id);
  if (!world) return std::nullopt;
  return core::compose(*world, translation(node.origin));
}

struct PartImage final {
  std::size_t part{};
  std::size_t begin{}, end{};
  Rect rect;  // rendered world rectangle
  // Trimmed, atlas convention; GAME-044: one picture per Size (GameCharacterAtlas::sizes).
  std::vector<std::vector<std::uint8_t>> pixels;
  TrimRect trim;  // main-Size texels
  std::uint32_t width{}, height{};  // untrimmed main-Size pixels
};

class AtlasBuilder final {
 public:
  AtlasBuilder(GameCharacterSnapshot& snapshot, GameCharacterPlan& plan, std::stop_token stop)
      : snapshot_(snapshot), plan_(plan), stop_(std::move(stop)) {}
  GameCharacterAtlas run();

 private:
  void check() const {
    if (stop_.stop_requested()) throw std::runtime_error("Export cancelled");
  }
  GameCharacterRow* row_of(const core::Uuid& id) {
    const auto found = std::ranges::find(plan_.rows, id.text(), &GameCharacterRow::id);
    return found == plan_.rows.end() ? nullptr : &*found;
  }
  void refuse(const core::Uuid& id, std::string reason) {
    if (auto* row = row_of(id); row && row->status != Status::refused) {
      row->status = Status::refused;
      row->reason = std::move(reason);
    }
  }
  void assign_items(const core::EvaluatedScene& scene);
  void check_scopes(const core::EvaluatedScene& scene);
  void render(const core::EvaluatedScene& scene, PartImage& image);
  void place(const PartImage& image, const PackPlacement& placement, GameCharacterRegion& region);

  GameCharacterSnapshot& snapshot_;
  GameCharacterPlan& plan_;
  std::stop_token stop_;
  GameCharacterAtlas atlas_;
  std::vector<PartImage> images_;
  std::unordered_map<std::string, std::size_t> part_index_, node_index_;
};

void AtlasBuilder::assign_items(const core::EvaluatedScene& scene) {
  const auto& document = snapshot_.rest.document;
  const auto& items = scene.items.view();
  std::vector<std::size_t> counts(plan_.parts.size());
  images_.resize(plan_.parts.size());
  for (std::size_t p = 0; p < images_.size(); ++p) {
    images_[p].part = p;
    images_[p].begin = SIZE_MAX;
  }
  for (std::size_t i = 0; i < items.size(); ++i) {
    std::optional<std::size_t> part;
    for (auto id = std::optional{items[i].owner}; id && *id != plan_.root; id = document.parent_of(*id)) {
      if (const auto found = part_index_.find(id->text()); found != part_index_.end()) {
        part = found->second;
        break;
      }
    }
    if (!part) continue;
    auto& image = images_[*part];
    image.begin = std::min(image.begin, i);
    image.end = std::max(image.end, i + 1);
    ++counts[*part];
  }
  for (auto& image : images_) {
    if (image.begin == SIZE_MAX) {
      image.begin = image.end = 0;
      continue;
    }
    if (counts[image.part] != image.end - image.begin)
      refuse(plan_.parts[image.part].id,
             "Other cutouts draw between its pieces at rest. Group its pieces so they draw together.");
  }
}

void AtlasBuilder::check_scopes(const core::EvaluatedScene& scene) {
  for (const auto& scope : scene.paint_scopes) {
    if (scope.begin == scope.end) continue;
    if (game_character_clip_scope(plan_, scope)) continue;  // GAME-034: the game clips
    const bool composites = !scope.filters.empty() || scope.opacity != 1.0 || scope.clip || scope.shape_clip ||
        scope.pattern || scope.filter_layer || scope.reaches_artwork ||
        (scope.blend_mode != core::BlendMode::pass_through && scope.blend_mode != core::BlendMode::normal);
    if (!composites) continue;
    if (node_index_.contains(scope.owner.text())) {
      refuse(scope.owner, "Effects, masks or opacity on this Group combine several cutouts, which a game draws one "
                          "by one. Move the effect onto the cutouts or remove it.");
      continue;
    }
    // A scope that cuts through a cutout's items belongs to neither: refuse that cutout.
    for (const auto& image : images_) {
      if (image.begin == image.end) continue;
      const bool inside = scope.begin >= image.begin && scope.end <= image.end;
      const bool around = scope.begin <= image.begin && scope.end >= image.end;
      const bool apart = scope.end <= image.begin || scope.begin >= image.end;
      if (!inside && !around && !apart)
        refuse(plan_.parts[image.part].id, "An effect reaches across this cutout and others. "
                                           "Keep effects inside one cutout.");
    }
  }
}

void AtlasBuilder::render(const core::EvaluatedScene& scene, PartImage& image) {
  const auto& items = scene.items.view();
  Rect rect;
  for (auto i = image.begin; i < image.end; ++i) {
    const auto& item = items[i];
    rect = unite(rect, item.visual_bounds.empty() ? item.transformed_bounds : item.visual_bounds);
  }
  std::vector<core::EvaluatedPaintScope> scopes;
  for (const auto& scope : scene.paint_scopes) {
    if (scope.begin < image.begin || scope.end > image.end || scope.begin == scope.end) continue;
    if (game_character_clip_scope(plan_, scope)) continue;  // GAME-034: the game clips
    auto kept = scope;
    kept.begin -= image.begin;
    kept.end -= image.begin;
    rect = unite(rect, scope.visual_bounds);
    scopes.push_back(std::move(kept));
  }
  // Snap to the atlas pixel grid with a one-pixel antialiasing guard. GAME-044: the grid is the
  // smallest Size's, so the picture at every Size is a whole number of texels (one grid: as before).
  const double scale = core::game_character_page_scale(plan_.settings);
  const auto grid = atlas_.grid;
  const double snap = scale / grid;
  const double x = std::floor(rect.x * snap - 1) / snap;
  const double y = std::floor(rect.y * snap - 1) / snap;
  const double right = std::ceil((rect.x + rect.width) * snap + 1) / snap;
  const double bottom = std::ceil((rect.y + rect.height) * snap + 1) / snap;
  image.rect = {x, y, right - x, bottom - y};
  const auto width = static_cast<double>(std::llround(image.rect.width * scale));
  const auto height = static_cast<double>(std::llround(image.rect.height * scale));
  double largest = 1;
  for (const auto& size : atlas_.sizes) largest = std::max(largest, size.ratio);
  if (!std::isfinite(width) || width < 1 || height < 1 || width * height * largest * largest > kMaximumPartPixels) {
    refuse(plan_.parts[image.part].id, largest > 1
               ? "This cutout is larger than 16 million atlas pixels at the largest Size. "
                 "Lower Atlas Scale, turn off the larger Size or split the cutout."
               : "This cutout is larger than 16 million atlas pixels at this Atlas Scale. "
                 "Lower Atlas Scale or split the cutout.");
    return;
  }
  auto isolated = scene;
  isolated.paint_identity = std::make_shared<const std::uint8_t>(std::uint8_t{0});
  isolated.items = std::vector<core::DrawItem>(items.begin() + std::ptrdiff_t(image.begin),
                                               items.begin() + std::ptrdiff_t(image.end));
  for (auto& item : isolated.items.edit()) item.composite_scopes.clear();
  isolated.paint_scopes = std::move(scopes);
  // The renderer clips artwork to its artboard; a cutout may lie partly off the board, so
  // every board of the isolated scene becomes the cutout's own rectangle (items are drawn
  // in world space, so their pixels do not move).
  for (auto& board : isolated.artboards) {
    board.color.alpha = 0;
    board.transform = core::TransformIntent{};
    board.transform.position = {image.rect.x, image.rect.y};
    board.width = image.rect.width;
    board.height = image.rect.height;
    board.world_bounds = image.rect;
    board.world_quad = {core::Point{image.rect.x, image.rect.y}, core::Point{image.rect.x + image.rect.width, image.rect.y},
                        core::Point{image.rect.x + image.rect.width, image.rect.y + image.rect.height},
                        core::Point{image.rect.x, image.rect.y + image.rect.height}};
    board.seamless = core::ArtboardSeamless::off;
  }
  isolated.artboard_color.alpha = 0;
  isolated.artboard_bounds = image.rect;
  isolated.artboard_width = image.rect.width;
  isolated.artboard_height = image.rect.height;
  isolated.artboard_transform = core::TransformIntent{};
  isolated.artboard_transform.position = {image.rect.x, image.rect.y};
  isolated.full_redraw = true;
  const auto raster = snapshot_.rasterizer(isolated, image.rect, scale, stop_);
  check();
  image.width = static_cast<std::uint32_t>(width);
  image.height = static_cast<std::uint32_t>(height);
  if (raster.width != image.width || raster.height != image.height ||
      raster.rgba.size() != std::size_t(image.width) * image.height)
    throw std::runtime_error("The production renderer returned an unexpected cutout size.");
  atlas_.render_ms += raster.render_ms + raster.readback_ms;
  atlas_.rendered_pixels += raster.rgba.size();
  const auto converted = atlas_pixels(raster.rgba);
  image.trim = trim_transparent(converted, image.width, image.height);
  if (image.trim.width == 0) {
    if (auto* row = row_of(plan_.parts[image.part].id); row && row->status != Status::refused) {
      row->status = Status::not_in_output;
      row->reason = "Draws nothing at rest.";
    }
    return;
  }
  // GAME-044: the same rectangle at the other Sizes; the trim is the union of every Size's,
  // on the grid, so each Size's picture is the main picture's rectangle times its ratio.
  std::vector<std::vector<std::uint8_t>> others;
  auto left = image.trim.x, top = image.trim.y;
  auto right_edge = image.trim.x + image.trim.width, bottom_edge = image.trim.y + image.trim.height;
  for (std::size_t s = 1; s < atlas_.sizes.size(); ++s) {
    const double ratio = atlas_.sizes[s].ratio;
    const auto other = snapshot_.rasterizer(isolated, image.rect, scale * ratio, stop_);
    check();
    const auto other_width = static_cast<std::uint32_t>(std::llround(image.width * ratio));
    const auto other_height = static_cast<std::uint32_t>(std::llround(image.height * ratio));
    if (other.width != other_width || other.height != other_height ||
        other.rgba.size() != std::size_t(other_width) * other_height)
      throw std::runtime_error("The production renderer returned an unexpected cutout size.");
    atlas_.render_ms += other.render_ms + other.readback_ms;
    atlas_.rendered_pixels += other.rgba.size();
    others.push_back(atlas_pixels(other.rgba));
    const auto trim = trim_transparent(others.back(), other_width, other_height);
    if (trim.width == 0) continue;
    left = std::min(left, static_cast<std::uint32_t>(std::floor(trim.x / ratio)));
    top = std::min(top, static_cast<std::uint32_t>(std::floor(trim.y / ratio)));
    right_edge = std::max(right_edge, static_cast<std::uint32_t>(std::ceil((trim.x + trim.width) / ratio)));
    bottom_edge = std::max(bottom_edge, static_cast<std::uint32_t>(std::ceil((trim.y + trim.height) / ratio)));
  }
  left = left / grid * grid;
  top = top / grid * grid;
  right_edge = std::min(image.width, (right_edge + grid - 1) / grid * grid);
  bottom_edge = std::min(image.height, (bottom_edge + grid - 1) / grid * grid);
  image.trim = {left, top, right_edge - left, bottom_edge - top};
  const auto cut = [&](const std::vector<std::uint8_t>& from, std::uint32_t from_width, double ratio) {
    const auto x0 = static_cast<std::uint32_t>(std::llround(image.trim.x * ratio));
    const auto y0 = static_cast<std::uint32_t>(std::llround(image.trim.y * ratio));
    const auto w = static_cast<std::uint32_t>(std::llround(image.trim.width * ratio));
    const auto h = static_cast<std::uint32_t>(std::llround(image.trim.height * ratio));
    std::vector<std::uint8_t> pixels(std::size_t(w) * h * 4);
    for (std::uint32_t row = 0; row < h; ++row) {
      const auto at = from.begin() + std::ptrdiff_t((std::size_t(y0 + row) * from_width + x0) * 4);
      std::copy(at, at + std::ptrdiff_t(w) * 4, pixels.begin() + std::ptrdiff_t(std::size_t(row) * w * 4));
    }
    return pixels;
  };
  image.pixels.clear();
  image.pixels.push_back(cut(converted, image.width, 1.0));
  for (std::size_t s = 1; s < atlas_.sizes.size(); ++s)
    image.pixels.push_back(cut(others[s - 1], static_cast<std::uint32_t>(std::llround(image.width * atlas_.sizes[s].ratio)),
                               atlas_.sizes[s].ratio));
}

void AtlasBuilder::place(const PartImage& image, const PackPlacement& placement, GameCharacterRegion& region) {
  const auto& document = snapshot_.rest.document;
  const auto& part = plan_.parts[image.part];
  region.part = image.part;
  region.x = placement.x;
  region.y = placement.y;
  region.width = image.trim.width;
  region.height = image.trim.height;
  region.rotated = placement.rotated;
  region.offset_x = image.trim.x;
  region.offset_y = image.trim.y;
  region.original_width = image.width;
  region.original_height = image.height;
  region.width_units = image.rect.width;
  region.height_units = image.rect.height;
  region.pixels = image.pixels;  // GAME-044: placed on a page by the layout
  const auto frame = node_frame(document, plan_.nodes[part.node]);
  const auto local = frame ? core::inverse(*frame) : std::nullopt;
  const auto parts = local ? core::decompose(*local) : std::nullopt;
  if (!parts) {
    refuse(part.id, "Its Bone or Group has a scale of zero at rest, so the cutout cannot be placed.");
    return;
  }
  // GAME-007 (found by the conformance check): under a Group that is rotated and scaled unevenly,
  // the upright cutout image is skewed in that Group's frame, which a region attachment cannot hold.
  if (parts->affine) {
    refuse(part.id, "A Group or Bone above it is rotated and scaled unevenly at rest, so a game would draw this "
                    "cutout distorted. Use the same Scale X and Y there, or put the rotation inside the scaled Group.");
    return;
  }
  const auto center = core::transform_point(
      *local, {image.rect.x + image.rect.width / 2, image.rect.y + image.rect.height / 2});
  region.center_x = center.x;
  region.center_y = center.y;
  region.rotation = parts->rotation;
  region.scale_x = parts->scale.x;
  region.scale_y = parts->scale.y;
}

GameCharacterAtlas AtlasBuilder::run() {
  if (!snapshot_.rasterizer) throw std::runtime_error("No renderer is available for the atlas.");
  // GAME-044: the Sizes written and the grid of the smallest one.
  atlas_.sizes = game_character_atlas_sizes(plan_.settings);
  atlas_.grid = game_character_atlas_grid(plan_.settings);
  for (std::size_t p = 0; p < plan_.parts.size(); ++p) part_index_[plan_.parts[p].id.text()] = p;
  for (std::size_t n = 0; n < plan_.nodes.size(); ++n) node_index_[plan_.nodes[n].id.text()] = n;
  const auto scene = evaluate_output(snapshot_.rest, stop_);
  check();
  assign_items(scene);
  check_scopes(scene);
  std::vector<std::size_t> packed;
  for (auto& image : images_) {
    check();
    if (image.begin == image.end) {
      if (plan_.parts[image.part].clip_mask) continue;  // GAME-034: a mask that draws nothing itself
      if (auto* row = row_of(plan_.parts[image.part].id); row && row->status != Status::refused) {
        row->status = Status::not_in_output;
        row->reason = "Draws nothing at rest.";
      }
      continue;
    }
    render(scene, image);
    if (image.trim.width > 0) packed.push_back(image.part);
  }
  // Rest bounds in character space: the root's runtime frame without its rotation and scale.
  const auto& document = snapshot_.rest.document;
  if (const auto root = node_frame(document, plan_.nodes.front())) {
    const auto& n = plan_.nodes.front();
    core::TransformIntent turn;
    turn.rotation = n.rotation;
    turn.scale = {n.scale_x, n.scale_y};
    if (const auto inverse_turn = core::inverse(core::affine_from(turn)))
      if (const auto to_character = core::inverse(core::compose(*root, *inverse_turn)))
        for (const auto part : packed) atlas_.rest_bounds = unite(atlas_.rest_bounds, bounds_through(*to_character, images_[part].rect));
  }
  // GAME-044: the regions keep their pictures; the layout places them on pages of at most the
  // Page Size (one page when they fit: the GAME-004 packing, unchanged).
  for (const auto part : packed) {
    GameCharacterRegion region;
    place(images_[part], PackPlacement{}, region);
    atlas_.regions.push_back(std::move(region));
  }
  if (auto problem = lay_out_game_character_pages(atlas_, plan_); !problem.empty()) {
    refuse(plan_.root, std::move(problem));
    return std::move(atlas_);
  }
  // Rest draw order: the order the parts' items draw, back to front.
  for (const auto part : packed) atlas_.draw_order.push_back(part);
  std::ranges::sort(atlas_.draw_order, {}, [&](std::size_t part) { return images_[part].begin; });
  return std::move(atlas_);
}

}  // namespace

GameCharacterAtlas build_game_character_atlas(GameCharacterSnapshot& snapshot, GameCharacterPlan& plan,
                                              std::stop_token stop) {
  if (plan.nodes.empty()) return {};
  // GAME-020: cutouts, and GAME-010's meshes, are measured in the forward-kinematics rest pose
  // (constraint tags and Bone limits off): the runtime applies the constraints itself.
  std::optional<GameCharacterSnapshot> unconstrained;
  if (!plan.constraints.program.empty()) {
    unconstrained = snapshot;
    if (!disable_game_character_constraints(unconstrained->rest.document)) unconstrained.reset();
  }
  // GAME-035: the slots are stored in Object Manager order; Draw Order moves them in every pose.
  if (!plan.draw_order.empty()) {
    if (!unconstrained) unconstrained = snapshot;
    reset_game_character_draw_order(unconstrained->rest.document, plan.root);
  }
  auto& rest = unconstrained ? *unconstrained : snapshot;
  // GAME-033: every cel of a Drawing Layer renders alone, as cutouts do, from the same rest.
  GameCharacterCelStage cels(rest, plan);
  // GAME-010: the render meshes of parts moved by Weighted Rig Bindings.
  auto atlas = AtlasBuilder(rest, plan, stop).run();
  cels.finish(atlas);  // GAME-033
  build_game_character_meshes(rest, plan, atlas, std::move(stop));
  if (plan.exportable()) finish_game_character_pages(atlas, plan);  // GAME-044: other Sizes, Alpha
  return atlas;
}

}  // namespace vecto::application
