#include "vecto/core/video_time_map.hpp"
#include "vecto/core/editor.hpp"
#include "vecto/core/image_limits.hpp"
#include "recording_import.hpp"
#include "vecto/core/gaussian_splat_source.hpp"
#include "vecto/core/gltf_hierarchy.hpp"
#include "vecto/core/spatial_viewport.hpp"
#include <algorithm>
#include <cmath>
#include <unordered_set>

namespace vecto::core {
namespace {
bool source_budget(const std::vector<ImageIntent>& incoming, const Document& document,
                   const auto& undo, const auto& redo) {
  std::unordered_set<const ImageOriginal*> originals;
  std::size_t bytes{};
  const auto account = [&](const auto& images) {
    for (const auto& image : images)
      if (image.original && originals.insert(image.original.get()).second) bytes += image.original->bytes.size();
  };
  account(incoming); account(document.raster.images());
  for (const auto* history : {&undo,&redo}) for (const auto& entry : *history) {
    if (entry.before.document) account(entry.before.document->raster.images());
    if (entry.after.document) account(entry.after.document->raster.images());
  }
  return bytes <= image_limits::retained_source_budget();
}
}
bool ImageCommands::can_retain_sources(const std::vector<ImageIntent>& images) const {
  return source_budget(images,editor_.session_.document,editor_.session_.undo,editor_.session_.redo);
}
void ImageCommands::retain_image_original(const ImageIntent& prepared) {
  auto* image = editor_.session_.document.mutable_find<ImageIntent>(prepared.id);
  // A glTF reference's splat object awaiting its first decode or its relinked reference's
  // file (placeholder digest; gaussian-splats.md section 11, GS-002) takes the decoded
  // source facts. Settings edited meanwhile stay; the crop box starts on the robust
  // bounds only for a never-decoded object.
  if (image && image->splat && prepared.splat && prepared.splat_source && image->locator == prepared.locator &&
      image->digest == std::string(64, '0') && prepared.digest != image->digest &&
      image->splat->gltf_mesh == prepared.splat->gltf_mesh && image->splat->gltf_primitive == prepared.splat->gltf_primitive) {
    auto hydrated = *image;
    auto& settings = *hydrated.splat;
    const auto& facts = *prepared.splat;
    if (settings.splat_count == 0) {
      settings.crop_center = facts.crop_center;
      settings.crop_size = facts.crop_size;
    }
    settings.robust_minimum = facts.robust_minimum;
    settings.robust_maximum = facts.robust_maximum;
    settings.splat_count = facts.splat_count;
    settings.sh_degree = facts.sh_degree;
    settings.lobes = facts.lobes;
    settings.antialiased = facts.antialiased;
    hydrated.digest = prepared.digest;
    hydrated.interpretation = prepared.interpretation;
    hydrated.splat_source = without_deleted_splats(prepared.splat_source, settings.deleted);
    (void)editor_.session_.document.raster.replace_image(prepared.id, std::move(hydrated));
    return;
  }
  if (image && image->digest == prepared.digest && image->locator == prepared.locator) {
    const bool texture_ready=prepared.original && image->original!=prepared.original &&
      std::ranges::any_of(editor_.session_.document.surface_materials.all().items,[&](const auto& material) {
        return material.graph && std::ranges::any_of(material.graph->nodes,[&](const auto& node) {
          return node.texture_source.kind==GraphTextureSourceKind::image && node.texture_source.target==prepared.id;
        });
      });
    if (prepared.original) image->original = prepared.original;
    if (prepared.video_source) image->video_source = prepared.video_source;
    const bool gltf_ready = image->gltf && prepared.gltf_source && image->gltf_source != prepared.gltf_source;
    if (image->gltf && prepared.gltf_source) image->gltf_source = prepared.gltf_source;
    // The decoded capture, shown without the points this object deleted (gaussian-splats.md section 12).
    const auto shown = image->splat && prepared.splat_source
        ? without_deleted_splats(prepared.splat_source, image->splat->deleted) : nullptr;
    const bool splat_ready = shown && image->splat_source != shown;
    if (shown) image->splat_source = shown;
    if (prepared.recording_source) image->recording_source = prepared.recording_source;
    if (texture_ready || gltf_ready || splat_ready || image->audio_source != prepared.audio_source || image->audio_pending != prepared.audio_pending ||
        image->audio_error != prepared.audio_error ||
        (image->video && prepared.video && image->video->has_audio != prepared.video->has_audio)) {
      auto hydrated = *image;
      hydrated.audio_source = prepared.audio_source;
      hydrated.audio_pending = prepared.audio_pending; hydrated.audio_error = prepared.audio_error;
      if (hydrated.video && prepared.video) {
        hydrated.video->has_audio = prepared.video->has_audio;
        if (!hydrated.video->editorial && prepared.video->editorial) hydrated.video->editorial = prepared.video->editorial;
      }
      // Publish source readiness so sampled intent and previously offline media refresh.
      (void)editor_.session_.document.raster.replace_image(prepared.id, std::move(hydrated));
    }
  }
}
ActionResult ImageCommands::place_images(std::vector<ImageIntent> images, CreationMode mode, bool reference) {
  return place_images(std::move(images), mode, reference, {});
}

ActionResult ImageCommands::place_images(std::vector<ImageIntent> images, CreationMode mode, bool reference,
                                         std::vector<RenderPassPlacement> render_passes) {
  if (!editor_.session_.document_open || editor_.session_.transaction || editor_.session_.text_edit ||
      (images.empty() && render_passes.empty()))
    return {false, "Finish the active edit before placing images"};
  if (reference && !render_passes.empty()) return {false, "Place Reference takes single images"};
  // Every pass of one EXR shares its source bytes; one image per file stands for them.
  auto sources = images;
  for (const auto& placement : render_passes) {
    if (placement.alpha) sources.push_back(*placement.alpha);
    else if (!placement.light.empty()) sources.push_back(placement.light.front());
    else if (!placement.filters.empty()) sources.push_back(placement.filters.front().filter);
  }
  if (!source_budget(sources,editor_.session_.document,editor_.session_.undo,editor_.session_.redo)) return {false,"Image sources and undo history exceed the " + image_limits::budget_text(image_limits::retained_source_budget()) + " limit"};
  std::ranges::stable_sort(images, {}, &ImageIntent::locator);
  const auto before = editor_.snapshot();
  Editor staged(editor_.session_.document);
  staged.session_.active_artboard_id = editor_.session_.active_artboard_id;
  auto targets = editor_.session_.selection;
  std::vector<Uuid> created;
  for (auto image : images) {
    if (image.gltf) image.gltf->timeline_offset = editor_.timeline_.current_frame / editor_.session_.document.timeline(editor_.session_.active_artboard_id).fps;
    if (image.video) {
      // Audio-only media and recording takes share VideoIntent but are inserted
      // at the playhead. Ordinary video retains its placement at the timeline origin.
      image.video->start_seconds = is_editorial_audio(image) || !image.video->take_id.empty()
          ? editor_.timeline_.current_frame / editor_.session_.document.timeline(editor_.session_.active_artboard_id).fps
          : 0;
    }
    staged.session_.selection = targets;
    const auto result = staged.creation.create_node(NodeKind::image, mode, ConstraintKind::hinge, &image);
    if (!result.ok) return result;
    for (const auto& id : staged.session_.selection.ordered) {
      const auto root = import_recording_artwork(staged.session_.document, id);
      if (root.text().empty()) return {false, "Cannot create recording artwork"};
      std::string error;
      if(!reconcile_gltf_hierarchy(staged.session_.document,root,error))return {false,error};
      if (const auto* imported=staged.session_.document.raster.find_image(root); imported && (imported->gltf || imported->splat)) {
        auto spatial=*imported;spatial.transform.spatial.enabled=true;
        if (!staged.session_.document.raster.replace_image(root,std::move(spatial)))
          return {false,"Cannot enable imported scene placement"};
      }
      created.push_back(root);
    }
    if (image.video) {
      const auto& timeline = staged.session_.document.timeline(editor_.session_.active_artboard_id);
      const auto end = std::ceil(video_clip_end(staged.session_.document, image) * timeline.fps);
      if (end > timeline.playback_end && end <= 1000000)
        if (!staged.session_.document.set_artboard_timeline(editor_.session_.active_artboard_id, timeline.fps,
            timeline.playback_start, static_cast<std::int32_t>(end)))
          return {false, "Cannot extend the timeline for this recording"};
    }
    if (mode == CreationMode::sibling) { targets.ordered = {created.back()}; targets.primary = created.back(); }
  }
  for (const auto& placement : render_passes) {
    staged.session_.selection = targets;
    if (const auto result = staged.creation.stage_render_passes(placement, mode); !result.ok) return result;
    for (const auto& id : staged.session_.selection.ordered) created.push_back(id);
    if (mode == CreationMode::sibling) { targets.ordered = {created.back()}; targets.primary = created.back(); }
  }
  if (reference) {
    auto& document = staged.session_.document;
    for (const auto& root : created) {
      // 3D sources remain selectable scene participants, including Place Reference.
      if (const auto* image = document.raster.find_image(root); image && (image->gltf || image->splat)) continue;
      auto* object = document.mutable_object_of(root);
      if (!object) return {false, "Cannot place the reference"};
      object->opacity = 0.5;
      object->locks.set(LockScope::selection, true);
      const auto* board = document.owning_artboard(root);
      if (!board || !document.set_guide({root}, true) ||
          !document.hierarchy.move_hierarchy({root}, {board->id, std::nullopt, 0}))
        return {false, "Cannot place the reference"};
    }
  }
  // First 3D import gets a real, authored output camera framed once. Existing
  // layer scenes and output cameras are preserved; rendering never auto-fits.
  std::unordered_set<Uuid> framed;
  for (const auto& root : created) {
    const auto& document = staged.session_.document;
    const auto* image = document.raster.find_image(root);
    const auto* board = document.owning_artboard(root);
    if (!image || !(image->gltf || image->splat) || !board || board->output_camera || !framed.insert(board->id).second) continue;
    const auto board_id = board->id;
    const bool existing_scene = std::ranges::any_of(editor_.session_.document.layers_3d.all(), [&](const auto& layer) {
      const auto* owner = editor_.session_.document.owning_artboard(layer.owner);
      return owner && owner->id == board_id;
    });
    if (existing_scene) continue;
    staged.evaluate();
    const auto bounds = spatial_selection_bounds(document, staged.frame.scene(), board_id, created);
    if (!bounds) continue;
    staged.session_.active_artboard_id = board_id;
    staged.session_.selection = {};
    if (const auto result = staged.cameras.create_camera(CreationMode::normal); !result.ok) return result;
    const auto camera = *staged.session_.selection.primary;
    if (const auto result = staged.cameras.make_output_camera(camera); !result.ok) return result;
    const auto view = output_camera_view(staged.session_.document, *staged.session_.document.find_artboard(board_id));
    if (!view) return {false, "Cannot initialize the imported scene camera"};
    if (const auto result = staged.cameras.begin_camera_navigation(camera); !result.ok) return result;
    if (const auto result = staged.cameras.stream_camera_navigation(frame_spatial_bounds(*view, *bounds)); !result.ok) return result;
    if (const auto result = staged.session.commit_transaction(); !result.ok) return result;
  }
  editor_.session_.document = std::move(staged.session_.document);
  editor_.session_.selection.ordered = std::move(created);
  editor_.session_.selection.primary = editor_.session_.selection.ordered.back();
  editor_.session_.selection.range_anchor = editor_.session_.selection.primary;
  editor_.evaluate(); editor_.push_history(reference ? "Place Reference" : images.empty() ? "Place Render Passes" :
      std::ranges::all_of(images, is_editorial_audio) ? "Place Audio" :
      std::ranges::any_of(images, is_editorial_audio) ? "Place Media" :
      std::ranges::any_of(images, [](const auto& image) { return image.video.has_value(); }) ? "Place Video" : "Place Images", before);
  return {true, {}};
}
ActionResult ImageCommands::replace_images(std::vector<ImageIntent> images, std::string label) {
  if (!editor_.session_.document_open || editor_.session_.transaction || editor_.session_.text_edit || images.empty())
    return {false, "Finish the active edit before updating images"};
  if (!source_budget(images,editor_.session_.document,editor_.session_.undo,editor_.session_.redo)) return {false,"Image sources and undo history exceed the " + image_limits::budget_text(image_limits::retained_source_budget()) + " limit"};
  auto candidate = editor_.session_.document;
  for (auto& image : images) {
    const auto* old = candidate.raster.find_image(image.id);
    if (old && (old->digest != image.digest || old->locator != image.locator || old->input_space != image.input_space ||
                old->alpha != image.alpha || old->pass != image.pass) &&
        std::ranges::any_of(candidate.raster.images(),[&](const auto& other) { return other.id != image.id && other.asset == image.asset; }))
      image.asset = make_uuid_v7();
    if (image.splat && image.splat_source) {
      // Deleted points belong to the file they were deleted from: another file shows all of its points.
      if (old && old->digest != image.digest) image.splat->deleted = {};
      image.splat_source = without_deleted_splats(image.splat_source, image.splat->deleted);
    }
    if(old && old->gltf && !old->gltf_source && old->digest!=image.digest &&
        std::ranges::find(candidate.surface_materials.all().imported_references,image.id)!=candidate.surface_materials.all().imported_references.end())
      return {false,"GLTF Material correspondence needs the original accepted source. Restore that source before updating, or import the changed file as a new reference; existing Materials and tags are unchanged."};
    if(old && old->gltf_source && !image.gltf_source)
      return {false,"GLTF Material correspondence is unavailable. Keep the original source or import a replacement as a new reference; existing Materials and tags are unchanged."};
    if(old && old->gltf_source && image.gltf_source && old->digest!=image.digest) {
      const auto& before=*old->gltf_source;
      const auto& after=*image.gltf_source;
      bool matches=before.materials==after.materials && before.textures.size()==after.textures.size() && before.images.size()==after.images.size();
      for(std::size_t i=0;i<before.materials.size();++i)
        for(std::size_t j=0;j<i;++j)if(before.materials[i]==before.materials[j])matches=false;
      if(matches)for(std::size_t i=0;i<before.textures.size();++i) {
        const auto& a=before.textures[i];const auto& b=after.textures[i];
        matches &= a.image==b.image && a.min_filter==b.min_filter && a.mag_filter==b.mag_filter && a.wrap_s==b.wrap_s && a.wrap_t==b.wrap_t;
      }
      if(matches)for(std::size_t i=0;i<before.images.size();++i)matches &= before.images[i].encoded==after.images[i].encoded;
      if(before.meshes.size()!=after.meshes.size())matches=false;
      else for(std::size_t m=0;m<before.meshes.size();++m) {
        if(before.meshes[m].primitives.size()!=after.meshes[m].primitives.size()){matches=false;break;}
        for(std::size_t p=0;p<before.meshes[m].primitives.size();++p)
          matches &= before.meshes[m].primitives[p].material==after.meshes[m].primitives[p].material;
      }
      if(!matches)return {false,"GLTF Material correspondence could not be validated. The reference, Materials, tags and overrides are unchanged. Restore the original source or import the changed file as a new reference."};
    }
    if (candidate.effective_lock(image.id, LockScope::full_branch) ||
        !candidate.raster.replace_image(image.id, image)) return {false, "Image update is no longer eligible"};
    std::string error;
    if(!reconcile_gltf_hierarchy(candidate,image.id,error))return {false,error};
    candidate.surface_materials.advance_revision(image.id,image.digest);
  }
  // Path controls mirror the accepted media sources. Relink from the inspector,
  // Python or MCP updates bindings and sources in the same undo record.
  for (const auto& record : candidate.custom_properties.all())
    for (const auto& property : record.properties) {
      if (property.type != CustomPropertyType::path || property.media_targets.empty() ||
          std::ranges::none_of(images, [&](const auto& image) {
            return std::ranges::find(property.media_targets, image.id) != property.media_targets.end();
          })) continue;
      if (candidate.effective_lock(record.owner, LockScope::full_branch))
        return {false, "A Path control bound to this media belongs to a locked object"};
      std::optional<std::string> locator;
      bool mixed{};
      for (const auto& target : property.media_targets) {
        const auto* source = candidate.raster.find_image(target);
        if (!source || !valid_custom_path_source(*source))
          return {false, "A Path control requires a still image, video or audio media target"};
        if (!locator) locator = source->locator;
        else mixed |= *locator != source->locator;
      }
      candidate.custom_properties.mutable_find(record.owner, property.id)->value = mixed ? std::string{} : *locator;
    }
  if (candidate == editor_.session_.document) return {true, {}};
  const auto before = editor_.snapshot(); editor_.session_.document = std::move(candidate);
  editor_.evaluate(); editor_.push_history(std::move(label), before);
  return {true, {}};
}
ActionResult ImageCommands::reset_image_native_size() {
  std::vector<ImageIntent> images;
  for (const auto& id : editor_.session_.selection.ordered) {
    const auto* image = editor_.session_.document.raster.find_image(id);
    if (!image) continue;
    const auto pixels = editor_.evaluation_.evaluator().image_pixels(*image);
    if (!pixels || !pixels->width || !pixels->height)
      return {false, "Repair the image source before resetting native size"};
    images.push_back(*image);
    images.back().width = pixels->width; images.back().height = pixels->height;
  }
  return replace_images(std::move(images), "Reset Image to Native Size");
}
void ImageCommands::publish_image(std::string key, std::shared_ptr<const ImagePixels> pixels) {
  editor_.evaluation_.evaluator().publish_image(editor_.session_.document, std::move(key), std::move(pixels));
  editor_.evaluate();
}
void ImageCommands::video_content_changed() {
  editor_.evaluation_.evaluator().invalidate_playback_cache();
}
void ImageCommands::video_frame_ready(const Uuid& image) {
  editor_.evaluation_.evaluator().video_frame_ready(editor_.session_.document, image);
  editor_.evaluate();
}

void ImageCommands::set_appearance_probe_renderer(AppearanceProbeRenderer renderer) {
    editor_.evaluation_.evaluator().set_appearance_probe_renderer(std::move(renderer));
  }

} // namespace vecto::core
