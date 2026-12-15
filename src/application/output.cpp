#include "vecto/application/output.hpp"
#include "output_pixel_snap.hpp"
#include "vecto/core/fx_graph.hpp"
#include "vecto/core/compact_image_pixels.hpp"
#include "vecto/application/output_memory.hpp"
#include "vecto/core/playback_cache_scene.hpp"
#include "vecto/core/data_source_commands.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/evaluation_commands.hpp"
#include "vecto/core/timeline_commands.hpp"
#include "vecto/core/image_commands.hpp"
#include "vecto/core/artboard_commands.hpp"
#include "vecto/core/artboard_dependencies.hpp"
#include "vecto/core/artboard_render_settings.hpp"
#include "output_capture.hpp"
#include "../evaluation/layer_3d_evaluation.hpp"
#include "../evaluation/text_font_resources.hpp"
#include "vecto/core/document_properties.hpp"
#include "vecto/core/text_typography.hpp"
#include "vecto/application/output_limits.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/group_intent.hpp"
#include "vecto/core/material_object.hpp"
#include "vecto/core/fluid_intent.hpp"
#include "vecto/core/physics.hpp"
#include "vecto/core/rope.hpp"
#include <algorithm>
#include <bit>
#include <chrono>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <string>
#include <thread>
#include <unordered_set>

namespace vecto::application {
namespace {
void cancelled(std::stop_token stop) {
  if (stop.stop_requested()) throw std::runtime_error("Render cancelled");
}
void validate_mapping(double width, double height, double scale) {
  if (!std::isfinite(width) || !std::isfinite(height) || !std::isfinite(scale) ||
      width <= 0 || height <= 0 || scale < .01 || scale > 8)
    throw std::runtime_error("Render size must be finite and positive; scale is 1–800%");
}
OutputSize checked_size(double w, double h, double scale) {
  if (!std::isfinite(w) || !std::isfinite(h) || w < 1 || h < 1 ||
      w > maximum_output_axis || h > maximum_output_axis || w * h > maximum_output_pixels)
    throw std::runtime_error("Render exceeds the 512 MiB F16 frame (8192 x 8192) / 16384-pixel dimension limit");
  const auto width=static_cast<std::uint32_t>(w), height=static_cast<std::uint32_t>(h);
  return {width,height,static_cast<std::size_t>(width)*std::min(height,output_strip_rows(width))*16,scale};
}
}
OutputSize output_size(double width, double height, double scale) {
  validate_mapping(width, height, scale);
  return checked_size(std::ceil(width * scale), std::ceil(height * scale), scale);
}
namespace {
// Upscale enlarges the rendered grid by whole pixels: the delivered size and the
// document-to-pixel scale grow by the factor, while rendering keeps the smaller grid.
OutputSize upscaled(OutputSize rendered, const RasterExportPreset& preset) {
  if (!core::raster_pixel_output(preset.format) || preset.upscale <= 1) return rendered;
  if (preset.upscale > core::kMaximumOutputUpscale)
    throw std::runtime_error("Upscale must be 1–16");
  const double factor = preset.upscale;
  auto result = checked_size(rendered.width * factor, rendered.height * factor, rendered.scale * factor);
  result.upscale = preset.upscale;
  return result;
}
OutputSize rendered_size(double width, double height, const RasterExportPreset& preset) {
  if (preset.sizing == OutputSizing::scale) return output_size(width, height, preset.scale);
  if (preset.sizing != OutputSizing::exact_width && preset.sizing != OutputSizing::exact_height)
    throw std::runtime_error("Unsupported output sizing mode");
  if (!preset.exact_pixels || preset.exact_pixels > 16384)
    throw std::runtime_error("Exact output dimension must be 1–16384 pixels");
  const bool by_width = preset.sizing == OutputSizing::exact_width;
  const double axis = by_width ? width : height;
  const double other = by_width ? height : width;
  const double scale = preset.exact_pixels / axis;
  validate_mapping(width, height, scale);
  const double companion = other * scale;
  // Division/multiplication can put an integral ratio a few ULPs above an
  // integer. Do not add a spurious row; genuine fractional coverage rounds up.
  const double nearest = std::round(companion);
  const double tolerance = 8 * std::numeric_limits<double>::epsilon() * std::abs(companion);
  const double rounded = nearest >= 1 && std::abs(companion - nearest) <= tolerance
      ? nearest : std::ceil(companion);
  return checked_size(by_width ? preset.exact_pixels : rounded,
                      by_width ? rounded : preset.exact_pixels, scale);
}
}
OutputSize resolve_output_size(double width, double height, const RasterExportPreset& preset) {
  return upscaled(rendered_size(width, height, preset), preset);
}
void validate_output_profile(const RasterExportPreset& preset, const core::OutputColorProfile& profile) {
  if (profile.cmyk() && (preset.format == OutputFormat::png || preset.format == OutputFormat::jpeg))
    throw std::runtime_error("PNG and JPEG deliver RGB only; choose TIFF for the CMYK output profile");
}
void validate_output_preset(const RasterExportPreset& preset, core::Color artboard_background) {
  if (!core::valid_output_preset(core::canonical_output_preset(preset)))
    throw std::runtime_error("Invalid output format or codec settings");
  if (preset.format == OutputFormat::jpeg && artboard_background.alpha != 1)
    throw std::runtime_error("JPEG requires an opaque artboard background; change Artboard Settings");
}
OutputSize resolve_output_size(const core::ArtboardIntent& board, const RasterExportPreset& preset) {
  if(!core::valid_artboard_settings(board.settings,board.width,board.height))
    throw std::runtime_error("Invalid artboard print settings");
  const auto& bleed=board.settings.bleed;
  const double width=board.width+bleed.left+bleed.right,height=board.height+bleed.top+bleed.bottom;
  if(preset.sizing!=OutputSizing::scale) return resolve_output_size(width,height,preset);
  validate_mapping(width,height,preset.scale);
  const double scale=preset.scale*board.settings.resolution_ppi/core::document_pixels_per_inch;
  return upscaled(checked_size(std::ceil(width*scale),std::ceil(height*scale),scale),preset);
}
std::uint32_t material_output_size(const core::Document& document, core::Uuid artboard) {
  const auto material = core::artboard_material(document, artboard);
  const auto* primitive = material ? document.find_primitive(*material) : nullptr;
  return primitive ? primitive->material_output_size : 0;
}
OutputSize resolve_output_size(const core::Document& document, const core::ArtboardIntent& board,
                               const RasterExportPreset& preset) {
  return resolve_output_size(board, preset, material_output_size(document, board.id));
}
OutputSize resolve_output_size(const core::ArtboardIntent& board, const RasterExportPreset& preset,
                               std::uint32_t material_output_size) {
  if (!material_output_size || preset.sizing != OutputSizing::scale || !core::raster_pixel_output(preset.format))
    return resolve_output_size(board, preset);
  // A Material artboard renders its texture (procedural-materials.md MAT-013): at 1x its
  // Output Size on the longer side, the shorter side rounded like the texture. The print
  // resolution does not apply; bleed is drawn at the texture scale.
  if (!core::valid_artboard_settings(board.settings, board.width, board.height))
    throw std::runtime_error("Invalid artboard print settings");
  validate_mapping(board.width, board.height, preset.scale);
  const auto extent = core::material_texture_extent(board.width, board.height, material_output_size);
  const double scale = extent.scale * preset.scale;
  const auto& bleed = board.settings.bleed;
  const auto pixels = [&](std::uint32_t texels, double margin) {
    const double exact = texels * preset.scale + margin * scale;
    // An exact product a few ULPs above a whole pixel adds no row.
    return std::ceil(exact - 1e-9 * std::max(1.0, exact));
  };
  return upscaled(checked_size(pixels(extent.width, bleed.left + bleed.right),
                               pixels(extent.height, bleed.top + bleed.bottom), scale), preset);
}
namespace {
// NaN Cleanup's Highlight is an editing aid: renders show the repaired picture.
template<class Programs>
bool has_view_highlight(const Programs& programs) {
  for (const auto& style : programs) {
    for (const auto& effect : style.effects) {
      if (effect.type == core::EffectType::nan_cleanup && effect.nan_cleanup.highlight) return true;
    }
  }
  return false;
}
template<class Programs>
void drop_view_highlights(Programs& programs) {
  for (auto& style : programs) {
    for (auto& effect : style.effects) effect.nan_cleanup.highlight = false;
  }
}
bool light_transparency(core::TransparencyBackground background) noexcept {
  return background == core::TransparencyBackground::checkerboard_light || background == core::TransparencyBackground::white;
}
}
std::string output_background_warning(const RasterExportPreset& preset, core::Color artboard_background,
                                      core::TransparencyBackground transparency) {
  if (!core::video_output_format(preset.format) || artboard_background.alpha == 1) return {};
  return std::string("Transparent artboard background: video renders over ") +
      (light_transparency(transparency) ? "white" : "black") + ", the canvas transparency background";
}
core::Color video_matte(core::Color artboard_background, core::TransparencyBackground transparency) noexcept {
  if (artboard_background.alpha == 1) return artboard_background;
  return light_transparency(transparency) ? core::Color{1.0, 1.0, 1.0, 1.0} : core::Color{0.0, 0.0, 0.0, 1.0};
}
OutputSnapshot capture_output(const core::EditorServices& editor, RasterExportPreset preset) {
  return capture_output(editor, editor.session.active_artboard_id(), preset);
}
static OutputSnapshot capture_output_values(const core::EditorServices& editor, core::Uuid id, RasterExportPreset preset,
    const core::Uuid& setting_id, const core::ArtboardRenderValues* values, bool simulation_replay=false,
    const core::ResourceBudget* budget=nullptr, bool displayed=false) {
  if (!editor.session.document_open()) throw std::runtime_error("Open a document before rendering");
  // View previews follow an edit in progress; delivery waits for it to finish.
  if (!displayed && (editor.session.transaction_active() || editor.session.text_edit()))
    throw std::runtime_error("Finish or cancel the active edit before rendering");
  const auto& document = displayed ? editor.session.displayed_document() : editor.session.document();
  const auto* board = document.find_artboard(id);
  if (!board) throw std::runtime_error("The current artboard is no longer available");
  auto memory = budget ? std::make_shared<OutputMemory>(*budget, document) : nullptr;
  auto configured = *board;
  // The displayed document is re-published by evaluation, which render-setting edits do
  // not trigger: its settings can be stale, so they come from the authored artboard.
  if (displayed) {
    const auto* authored = editor.session.document().find_artboard(id);
    if (!authored) throw std::runtime_error("The current artboard is no longer available");
    configured.render_settings = authored->render_settings;
    core::set_artboard_render_values(configured, core::artboard_render_values(*authored));
  }
  const auto* setting = setting_id.text().empty() ? core::active_render_setting(configured) :
      core::find_render_setting(configured, setting_id);
  if (!setting) throw std::runtime_error("The render setting is no longer available");
  const auto captured_setting = setting->id;
  const auto captured_name = setting->name;
  if (values) {
    if (!core::valid_render_values(*values) || !core::activate_render_setting(configured, captured_setting))
      throw std::runtime_error("Invalid captured render settings");
    core::set_artboard_render_values(configured, *values);
  }
  board = &configured;
  preset=core::canonical_output_preset(preset);
  const auto size = resolve_output_size(document, *board, preset);
  validate_output_preset(preset, core::artboard_background(*board));
  OutputSnapshot snapshot;
  snapshot.document = document;
  snapshot.artboard = id;
  snapshot.source_revision = document.mutation_revision();
  snapshot.frame = editor.timeline.current_frame();
  snapshot.data_tables = editor.data_sources.output_tables();
  snapshot.preset = preset;
  snapshot.size = size;
  // Solo is an audition: a render always contains the full mix.
  snapshot.document.set_animation_layer_view({});
  snapshot.memory = std::move(memory);
  snapshot.fx_bakes = valid_fx_bakes(document, &snapshot.fx_bake_compact);
  snapshot.simulation_replay=simulation_replay;
  snapshot.transparency_background=editor.session.transparency_background();
  snapshot.layer_3d_support = core::inspect_layer_3d_support(document);
  snapshot.render_setting = captured_setting; snapshot.render_setting_name = captured_name;
  if (values && !snapshot.document.replace_artboard(std::move(configured)))
    throw std::runtime_error("Unable to capture the render setting");
  const auto required = core::artboard_dependencies(document,id);
  // Remove referring overview boards before their otherwise-unused sources.
  while(snapshot.document.artboards().size()>required.size()) {
    bool removed{};const auto boards=snapshot.document.artboards();
    for(const auto& other:boards)if(!required.contains(other.id)&&snapshot.document.erase_artboard(other.id))removed=true;
    if(!removed)throw std::runtime_error("Unable to isolate the captured composition dependencies");
  }
  if(!snapshot.document.finite())throw std::runtime_error("The output dependency closure contains a broken reference");
  pin_output_resources(editor,snapshot);
  return snapshot;
}
OutputSnapshot capture_output(const core::EditorServices& editor, core::Uuid id, RasterExportPreset preset) {
  return capture_output_values(editor, id, preset, {}, nullptr);
}
OutputSnapshot capture_output(const core::EditorServices& editor, core::Uuid id, RasterExportPreset preset,
                              const core::ResourceBudget& budget) {
  return capture_output_values(editor, id, preset, {}, nullptr, false, &budget);
}
OutputSnapshot capture_replay_output(const core::EditorServices& editor, core::Uuid id, RasterExportPreset preset) {
  return capture_output_values(editor,id,preset,{},nullptr,true);
}
OutputSnapshot capture_output(const core::EditorServices& editor, core::Uuid id, core::Uuid setting,
                              const core::ArtboardRenderValues& values) {
  return capture_output_values(editor, id, values.output_preset, setting, &values);
}
OutputSnapshot capture_output_preview(const core::EditorServices& editor, core::Uuid id, core::Uuid setting,
                                      const core::ArtboardRenderValues& values) {
  return capture_output_values(editor, id, values.output_preset, setting, &values, false, nullptr, true);
}
OutputSnapshot capture_replay_output(const core::EditorServices& editor, core::Uuid id, core::Uuid setting,
                                     const core::ArtboardRenderValues& values) {
  return capture_output_values(editor, id, values.output_preset, setting, &values, true);
}
void pin_output_resources(const core::EditorServices& editor,OutputSnapshot& snapshot) {
  if (!snapshot.simulation_replay && has_live_physics(snapshot.document))
    throw std::runtime_error("Live physics output awaits deterministic background replay qualification");
  std::size_t font_bytes{};
  std::unordered_set<std::uint64_t> font_keys;
  // Keyed weight or stretch can select a face the playhead's layout never used.
  std::unordered_set<core::Uuid> animated_fonts;
  for (const auto& track : snapshot.document.composed_read_animation_tracks()) {
    const auto property = core::text_unranged_property(track.property);
    if (property == core::kTextFontWeight || property == core::kTextFontStretch) animated_fonts.insert(track.owner);
  }
  const auto pin_fonts = [&](const core::Uuid& owner, const core::TextIntent* text) {
    auto fonts=editor.evaluation.evaluator().accepted_text_fonts(owner);
    // Text hidden at the playhead has no accepted layout, yet any other output frame can show
    // it: freeze its faces now, because evaluation must never consult mutable fonts later. A
    // refused request stays incomplete, and only fails a frame that actually needs the text.
    if (text && (fonts.blobs.empty() || animated_fonts.contains(owner)))
      (void)core::text_resources::complete_text_fonts(snapshot.document, *text, fonts);
    for (const auto& font : fonts.blobs) if (font_keys.insert(font->fingerprint).second) {
      if (snapshot.memory) snapshot.memory->pin(font->bytes.size());
      font_bytes += font->bytes.size();
    }
    for (const auto& alias : fonts.family_aliases) font_bytes += alias.requested.size() + alias.resolved.size();
    snapshot.fonts.emplace(owner.text(),std::move(fonts));
  };
  for (const auto& text : snapshot.document.texts()) pin_fonts(text.id, &text);
  for (const auto& group : snapshot.document.groups()) if (group.dimension) pin_fonts(group.id, nullptr);
  if (font_bytes > 128ULL*1024*1024) throw std::runtime_error("Captured fonts exceed 128 MiB");
  std::size_t bytes{};
  for (const auto& image : snapshot.document.raster.images()) {
    if (image.gltf) {
      if (!image.gltf_source) throw std::runtime_error("Unresolved glTF reference: " + image.name + "; use Relink / Update Image");
      // The snapshot retains the immutable source and its import-budget lease.
      // Output evaluates its animation and rasterizes each requested frame.
      continue;
    }
    if (image.splat) {
      if (!image.splat_source)
        throw std::runtime_error("Unresolved Gaussian Splat reference: " + image.name + "; use Relink / Update Image");
      // The copied document retains the immutable capture.
      continue;
    }
    if (image.video) {
      if (core::is_editorial_audio(image)) {
        if (!image.audio_source || (image.audio_source->pcm.empty() && !image.audio_source->stream)) throw std::runtime_error("Unresolved audio: " + image.name);
        continue;
      }
      if (!image.video_source) {
        const bool sequence = image.video->editorial && image.video->editorial->sequence;
        // A hidden pass of a loaded sequence opens once shown; nothing asks for its frames.
        if (sequence && core::image_pass_deferred(snapshot.document, image)) continue;
        throw std::runtime_error((sequence ? "The image sequence cannot open under its Missing Frames setting: "
                                           : "Unresolved video: ") + image.name);
      }
      continue; // Sample the retained source at each output frame, never pin a still.
    }
    if (image.streamed) {  // Stream from Disk scans decode at each output frame.
      if (!image.video_source) throw std::runtime_error("Unresolved scan: " + image.name + "; use Relink / Update Image");
      continue;
    }
    const auto pixels = editor.evaluation.evaluator().image_pixels(image);
    if (!pixels || pixels->width > 16384 || pixels->height > 16384 || !core::has_cpu_pixels(*pixels))
      throw std::runtime_error("Unresolved image: " + image.name + "; use Relink / Update Image or assign its input space");
    const auto key = core::image_content_key(image);
    if (!snapshot.images.contains(key)) {
      const auto charge = core::image_pixel_bytes(*pixels);
      if (snapshot.memory) snapshot.memory->pin(charge);
      snapshot.images.emplace(key, pixels); bytes += charge;
    }
  }
  if (bytes > 512ULL * 1024 * 1024)
    throw std::runtime_error("Pinned output images exceed the 512 MiB asset allowance");
}
const core::EvaluatedScene& evaluate_complete_output_frame(core::RectangleEvaluator& evaluator,
    const OutputSnapshot& snapshot,double frame,std::stop_token stop) {
  const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(120);
  // Cancel also ends waits for Depth (AI) and Optical Flow inside evaluate_frame.
  evaluator.set_video_analysis_stop(stop);
  auto tables = snapshot.data_tables;
  std::vector<core::Uuid> replay_geometry;
  if(snapshot.simulation_replay)
    for(const auto& fluid:snapshot.document.physics.fluids())replay_geometry.push_back(fluid.owner);
  for (;;) {
    cancelled(stop);
    // A fluid publication changes geometry even between identical authored keys.
    // Retry invalidation too: a pending worker response consumes the first request.
    evaluator.invalidate_owners(replay_geometry);
    const auto evaluated=evaluator.evaluate_frame(snapshot.document,frame,snapshot.artboard);
    cancelled(stop);
    if (evaluator.physics_pending()) {
      if (!snapshot.simulation_replay) throw std::runtime_error("Live physics output requires qualified background replay");
      if (std::chrono::steady_clock::now()>=deadline) throw std::runtime_error("Simulation replay exceeded 120 seconds for one output sample");
      // Poll only the worker publication, never accept its interactive stale frame.
      std::this_thread::sleep_for(std::chrono::milliseconds(1));
      continue;
    }
    // Images named by Data Source cells load on demand: wait for them, then show them.
    if (tables) {
      bool timed_out{};
      if (auto loaded = core::DataTableSnapshot::with_requested_images(*tables, stop, deadline, timed_out)) {
        tables = std::move(loaded);
        evaluator.set_data_tables(tables, snapshot.document);
        continue;
      }
      cancelled(stop);
      if (timed_out) throw std::runtime_error("Images named by a Data Source took longer than 120 seconds to load");
    }
    if (evaluated.warning) {
      // Name the frame and object: the detail alone does not say what to fix in a long render.
      auto message = evaluated.warning->detail + " (frame " + std::to_string(static_cast<std::int64_t>(frame));
      if (evaluated.warning->owner) {
        const auto* text = snapshot.document.find_text(*evaluated.warning->owner);
        message += text ? ", text \"" + text->name + "\"" : ", object " + evaluated.warning->owner->text();
      }
      throw std::runtime_error(message + ")");
    }
    if (!evaluated.scene || evaluated.scene->quality!=evaluator.quality())
      throw std::runtime_error("Final evaluation did not complete");
    for (const auto& item:evaluated.scene->items)
      if (item.stale) throw std::runtime_error("Stale artwork cannot be exported");
    return *evaluated.scene;
  }
}
std::shared_ptr<const core::FxBakeFingerprintTable> valid_fx_bakes(const core::Document& document, bool* compact) {
  auto table = std::make_shared<core::FxBakeFingerprintTable>();
  if (compact) *compact = false;
  auto& store = core::FxBakeStore::instance();
  for (const auto& definition : document.appearance.style_definitions())
    for (const auto& effect : definition.effects) {
      if (effect.type != core::EffectType::fx_baker ||
          (effect.group && !core::fx_graph_container_of(definition.effects, effect))) continue;
      for (const auto& owner : document.appearance.style_owners(definition.id))
        for (const auto& [frame, info] : store.frames({document.id(), owner, effect.id}))
          if (const auto print = core::fx_bake_fingerprint(document, owner, effect.id, frame); print == info.fingerprint) {
            table->frames.emplace(std::pair{core::FxBakeFingerprintTable::key(owner, effect.id), frame}, *print);
            if (compact && info.format == core::FxBakerFormat::compact) *compact = true;
          }
    }
  return table;
}

core::EvaluatedScene evaluate_output(OutputSnapshot& snapshot, std::stop_token stop,
    core::AppearanceProbeRenderer appearance_probe, core::Document* sampled, core::EvaluationQuality quality,
    OutputEvaluation* reuse, const void* source) {
  cancelled(stop);
  // Admission allowance for the private evaluator. Actual retained scene is
  // charged below; internal evaluator scratch still needs allocator coverage.
  auto evaluation_memory = snapshot.memory ? snapshot.memory->reserve(
      1024U * 1024 + snapshot.memory->intent_bytes() * 4, "evaluation working allowance") : core::ResourceBudget::Lease{};
  if (!snapshot.layer_3d_support.document_generation)
    snapshot.layer_3d_support = core::inspect_layer_3d_support(snapshot.document);
  if (snapshot.preset.format != OutputFormat::svg && snapshot.preset.format != OutputFormat::pdf &&
      !snapshot.layer_3d_support.supported())
    throw std::runtime_error("3D output contains participants without a layer");
  // Root transforms are overview layout, not composition content transforms.
  const auto boards = snapshot.document.artboards();
  for (auto board : boards) {
    board.transform = {};
    if (!snapshot.document.replace_artboard(board))
      throw std::runtime_error("Unable to normalize the captured artboard layout");
  }
  OutputEvaluation local;
  auto& evaluation = reuse && source ? *reuse : local;
  if (!evaluation.evaluator || evaluation.source != source) {
    evaluation.source = source;
    evaluation.evaluator = std::make_unique<core::RectangleEvaluator>();
    auto& fresh = *evaluation.evaluator;
    fresh.set_output_artboard(snapshot.artboard); fresh.set_exclude_guides(true);
    fresh.set_appearance_probe_renderer(std::move(appearance_probe));
    fresh.set_quality(quality);
    fresh.set_output_fonts(snapshot.fonts);
    fresh.set_data_tables(snapshot.data_tables, snapshot.document);
    // Upscale enlarges finished pixels; evaluation detail follows the rendered grid.
    (void)fresh.set_view_scale(snapshot.size.scale / std::max<std::uint32_t>(snapshot.size.upscale, 1) *
        (snapshot.preset.format==OutputFormat::svg?snapshot.preset.svg_raster_scale:1));
    for (const auto& [key, pixels] : snapshot.images)
      fresh.publish_image(snapshot.document, key, pixels);
  }
  auto& evaluator = *evaluation.evaluator;
  evaluator.set_graph_channel_views(snapshot.graph_channel_views);
  // The snapshot is a modified copy: only fingerprints captured from the live document apply.
  const core::FxBakeFingerprintScope bakes(snapshot.fx_bakes);
  auto scene=evaluate_complete_output_frame(evaluator,snapshot,static_cast<double>(snapshot.frame),stop);
  if (scene.layers_3d) {
    auto publication = std::make_shared<core::Layer3DScene>(*scene.layers_3d);
    publication->support = snapshot.layer_3d_support;
    scene.layers_3d = std::move(publication);
  } else if (!snapshot.layer_3d_support.supported()) {
    auto publication = std::make_shared<core::Layer3DScene>();
    publication->support = snapshot.layer_3d_support;
    scene.layers_3d = std::move(publication);
  }
  if (sampled) *sampled = evaluator.frame_document() ? *evaluator.frame_document() : snapshot.document;
  core::retain_layer_3d_artboard(scene, snapshot.document, snapshot.artboard);
  if (scene.artboards.size() != 1) throw std::runtime_error("Captured artboard failed to evaluate");
  for (auto& item : scene.items) {
    if (item.stale) throw std::runtime_error("Stale artwork cannot be exported");
    item.instance_viewport_display = core::ClonerViewportDisplay::full;
    item.instance_show_index = false;
    if (has_view_highlight(item.style_program)) drop_view_highlights(item.style_program);
  }
  for (auto& scope : scene.paint_scopes) drop_view_highlights(scope.filters);
  auto& board = scene.artboards.front();
  board.active = false;
  const auto& bleed=snapshot.document.find_artboard(snapshot.artboard)->settings.bleed;
  board.seamless_page={bleed.left,bleed.top,board.width,board.height};
  board.width+=bleed.left+bleed.right; board.height+=bleed.top+bleed.bottom;
  board.transform.position={-bleed.left,-bleed.top};
  board.world_bounds={-bleed.left,-bleed.top,board.width,board.height};
  board.world_quad={core::Point{-bleed.left,-bleed.top},core::Point{board.width-bleed.left,-bleed.top},
      core::Point{board.width-bleed.left,board.height-bleed.top},core::Point{-bleed.left,board.height-bleed.top}};
  scene.artboard_bounds = board.world_bounds;
  scene.artboard_width = board.width; scene.artboard_height = board.height;
  scene.artboard_transform = board.transform; scene.artboard_color = board.color;
  scene.full_redraw = true; scene.dirty_region.reset(); scene.dirty_item_indices.clear();
  scene.manipulation_proxies.clear(); scene.point_sources.clear();
  attach_output_pixel_grid(scene, evaluator.frame_document() ? *evaluator.frame_document() : snapshot.document,
                           snapshot);
  if (snapshot.memory) snapshot.memory->scene(core::playback_scene_size(scene));
  return scene;
}
std::string playback_output_view(core::Uuid artboard, const OutputSize& size, const RasterExportPreset& preset) {
  // Pixel Snap and Anti-aliasing change the pixels of the same grid (Upscale is in the size).
  return "output:" + artboard.text() + ":" + std::to_string(size.width) + "x" + std::to_string(size.height) + ":" +
      std::to_string(std::bit_cast<std::uint64_t>(size.scale)) + ":snap" +
      std::to_string(static_cast<unsigned>(preset.pixel_snap)) + (preset.antialiasing ? ":aa" : ":hard");
}
bool has_live_physics(const core::Document& document) {
  return std::ranges::any_of(document.physics.rigid_bodies(), [](const auto& b) { return b.enabled; }) ||
      std::ranges::any_of(document.physics.ropes(), [](const auto& r) { return r.enabled; }) ||
      std::ranges::any_of(document.physics.fluids(), [](const auto& f) { return f.enabled; });
}
core::OutputColorProfile output_color_profile(const OutputSnapshot& snapshot) {
  // A Data channel file holds numbers: no color transform, declared sRGB (section 11).
  if(snapshot.channel_data) return core::ColorProfile::srgb;
  const auto* board=snapshot.document.find_artboard(snapshot.artboard);
  const auto fallback=snapshot.document.color.color_profile();
  if(board && board->settings.output_icc) return core::OutputColorProfile(board->settings.output_icc);
  return board && board->settings.output_profile ? *board->settings.output_profile : fallback;
}
} // namespace vecto::application
