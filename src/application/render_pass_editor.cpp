// PASS-001: Place builds a Render Passes group for a multichannel EXR with light passes,
// inserted like Place (ImageCommands::place_images); Beauty Pass Only turns it back into one image.
#include "vecto/core/creation_commands.hpp"
#include "vecto/core/editor.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/mask_object.hpp"
#include "vecto/core/render_pass_placement.hpp"
#include <algorithm>
#include <filesystem>
#include <stdexcept>

namespace vecto::core {
namespace {
// The Render Passes hierarchy under `root` (render_pass_placement.hpp). Every image
// is centered on its group; the EXR display window is shared by all passes.
void build_render_passes(Document& document, const Uuid& board, const Uuid& root, const RenderPassPlacement& placement) {
  const auto image = [&](const Uuid& parent, ImageIntent value, BlendMode blend, bool hidden) {
    value.transform = {};
    const auto name = value.name;
    const auto at = document.find_group(parent)->children.size();
    const auto id = document.raster.create_image({board, parent, at}, std::move(value));
    if (id.text().empty()) throw std::runtime_error("Unable to place render pass " + name);
    (void)document.rename_node(id, name);
    if (blend != BlendMode::normal) (void)document.set_object_compositing({id}, 1.0, blend);
    if (hidden) (void)document.set_visibility({id}, Visibility::off);
    return id;
  };
  const auto group = [&](const Uuid& parent, const std::string& name, BlendMode blend, bool hidden) {
    const auto at = document.find_group(parent)->children.size();
    const auto id = document.create_group({board, parent, at}, {}, name);
    if (id.text().empty()) throw std::runtime_error("Unable to create the " + name + " group");
    (void)document.set_object_compositing({id}, 1.0, blend);
    if (hidden) (void)document.set_visibility({id}, Visibility::off);
    return id;
  };
  if (placement.alpha) {
    // The render's alpha: coverage replaces the rebuilt group's alpha, its color stays.
    const auto source = image(root, *placement.alpha, BlendMode::normal, true);
    MaskObjectIntent mask;
    mask.name = "Alpha";
    mask.source = source;
    mask.mask.interpretation = MaskInterpretation::alpha;
    mask.mask.premultiplied = true;
    const auto id = document.masks.create({board, root, 0}, mask);
    if (id.text().empty()) throw std::runtime_error("Unable to create the Alpha Mask");
    auto edited = *document.masks.find(id);
    if (const auto world = document.world_matrix(id)) edited.anchor = *world;
    if (!document.masks.replace(std::move(edited))) throw std::runtime_error("Unable to anchor the Alpha Mask");
  }
  if (!document.finite()) throw std::runtime_error("The Alpha Mask is invalid");
  for (const auto& light : placement.light) (void)image(root, light, BlendMode::add, false);
  for (const auto& filter : placement.filters) {
    // The filter multiplies the sum of its lighting before the sum joins the beauty.
    const auto sub = group(root, filter.name, BlendMode::add, false);
    for (const auto& light : filter.lighting) (void)image(sub, light, BlendMode::add, false);
    (void)image(sub, filter.filter, BlendMode::multiply, false);
    auto edited = *document.find_group(sub);
    edited.blend_math = GroupBlendMath::linear;
    if (!document.replace_group(sub, edited)) throw std::runtime_error("Unable to set the filter group's Blend Math");
  }
  if (!placement.utility.empty()) {
    const auto utility = group(root, "Utility", BlendMode::pass_through, true);
    // Each pass is hidden too: showing the group must not decode every utility pass at once
    // (a 4K render's 29 passes exceed the decoded image budget); a pass decodes when shown.
    for (const auto& pass : placement.utility) (void)image(utility, pass, BlendMode::normal, true);
  }
}
}  // namespace

ActionResult CreationCommands::stage_render_passes(const RenderPassPlacement& placement, CreationMode mode) {
  try {
    auto& document = editor_.session_.document;
    if (document.hierarchy_roots(editor_.session_.selection.ordered).empty()) mode = CreationMode::normal;
    const auto creation = create_node(NodeKind::group, mode);
    if (!creation.ok) return creation;
    for (const auto& root : editor_.session_.selection.ordered) {
      auto group = *document.find_group(root);
      const auto* board = document.owning_artboard(root);
      if (mode == CreationMode::normal) group.transform.position = {board->width * .5, board->height * .5};
      // Isolated, so the passes add up to the beauty before the group composites.
      group.name = placement.name; group.blend_mode = BlendMode::normal; group.blend_math = GroupBlendMath::linear;
      if (!document.replace_group(root, group)) return {false, "Unable to create the Render Passes group"};
      build_render_passes(document, board->id, root, placement);
    }
    if (!document.finite()) return {false, "The placed render passes are invalid"};
    return {true, {}};
  } catch (const std::exception& error) { return {false, error.what()}; }
}

namespace {
void collect_pass_images(const Document& document, const Uuid& node, std::vector<const ImageIntent*>& images, bool& other) {
  for (const auto& child : *document.children_of(node)) {
    if (const auto* image = document.raster.find_image(child)) { images.push_back(image); continue; }
    if (document.masks.find(child)) continue;
    if (document.find_group(child) && document.children_of(child)) { collect_pass_images(document, child, images, other); continue; }
    other = true;
  }
}
}  // namespace

std::vector<const ImageIntent*> render_pass_group_images(const Document& document, const Uuid& group) {
  std::vector<const ImageIntent*> images;
  bool other = false;
  if (!document.find_group(group) || !document.children_of(group)) return {};
  collect_pass_images(document, group, images, other);
  if (other || images.size() < 2) return {};
  for (const auto* image : images) {
    const auto sequence = [](const ImageIntent& value) {
      return value.video && value.video->editorial && value.video->editorial->sequence;
    };
    const auto& first = *images.front();
    if (image->pass.empty() || (image->video && !sequence(*image)) || image->locator != first.locator) return {};
    if (sequence(*image)) {
      // Frames of one numbered series, however recently each image took in the folder's frames.
      if (!sequence(first) || image->video->editorial->sequence->prefix != first.video->editorial->sequence->prefix ||
          image->video->editorial->sequence->suffix != first.video->editorial->sequence->suffix) return {};
    } else if (image->digest != first.digest) {
      return {};
    }
  }
  return images;
}

ActionResult CreationCommands::use_single_render_pass(const std::vector<std::pair<Uuid, std::string>>& groups) {
  if (!editor_.session_.document_open || editor_.session_.transaction || editor_.session_.text_edit)
    return {false, "Finish the active edit before changing render passes"};
  if (groups.empty()) return {false, "Select a Render Passes group"};
  auto document = editor_.session_.document;
  std::vector<Uuid> created, removed;
  for (const auto& [id, pass] : groups) {
    const auto images = render_pass_group_images(document, id);
    if (images.empty()) return {false, "Beauty Pass Only takes Render Passes groups whose objects all show passes of one EXR"};
    if (!valid_image_pass_name(pass)) return {false, "Invalid render pass name"};
    if (document.effective_lock(id, LockScope::hierarchy)) return {false, "A selected Render Passes group is locked"};
    // Reusing the image that already shows this pass with automatic alpha keeps its decoded pixels.
    const auto found = std::ranges::find_if(images, [&](const ImageIntent* image) {
      return image->pass == pass && image->alpha == ImageAlpha::automatic; });
    auto value = **(found != images.end() ? found : images.begin());
    if (found == images.end()) {
      value.pass = pass;
      value.alpha = ImageAlpha::automatic;
      value.asset = make_uuid_v7();
      // A sequence's source is one pass's view on its frames; the image opens its own.
      if (value.video) value.video_source.reset();
    }
    const auto* object = document.object_of(id);
    const auto* board = document.owning_artboard(id);
    const auto parent = document.parent_of(id);
    const auto& siblings = parent ? *document.children_of(*parent) : board->children;
    const auto at = std::size_t(std::ranges::find(siblings, id) - siblings.begin());
    // A sequence's locator is its folder; its frames' shared name stands for the file.
    const auto frames = value.video ? value.video->editorial->sequence->prefix + value.video->editorial->sequence->suffix : std::string();
    const auto file = value.video ? std::filesystem::path(std::u8string(frames.begin(), frames.end())).u8string()
        : std::filesystem::path(std::u8string(value.locator.begin(), value.locator.end())).filename().u8string();
    // Only the source carries over from the pass image; its object state (hidden, Add, locks …)
    // gives way to the group's place, transform, opacity, blend mode and visibility.
    static_cast<VectoObjectIntent&>(value) = VectoObjectIntent("Image");
    value.name = file.empty() ? pass : std::string(file.begin(), file.end());
    value.transform = object->transform;
    value.visibility = object->visibility;
    value.opacity = object->opacity;
    value.blend_mode = object->blend_mode == BlendMode::pass_through ? BlendMode::normal : object->blend_mode;
    const auto image = document.raster.create_image({board->id, parent, at}, std::move(value));
    if (image.text().empty()) return {false, "Unable to create the single-pass image"};
    created.push_back(image); removed.push_back(id);
  }
  if (!document.erase_nodes(removed)) return {false, "Unable to remove the Render Passes groups"};
  if (!document.finite()) return {false, "The single-pass images are invalid"};
  const auto before = editor_.snapshot();
  editor_.session_.document = std::move(document);
  editor_.session_.selection.ordered = created;
  editor_.session_.selection.primary = created.back();
  editor_.session_.selection.range_anchor = created.back();
  editor_.evaluation_.evaluator().prune_to(editor_.session_.document);
  editor_.evaluate(); editor_.push_history("Beauty Pass Only", before);
  return {true, {}};
}
}  // namespace vecto::core
