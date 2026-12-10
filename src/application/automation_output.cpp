#include "vecto/core/automation_output.hpp"
#include "vecto/core/artboard_commands.hpp"
#include "vecto/core/artboard_render_settings.hpp"
#include "vecto/core/editor_core.hpp"

#include <algorithm>
#include <cctype>
#include <string>
#include <system_error>

// API-017: render settings of explicit artboards, their edits through the Output window's command and local
// history, and the plan of one export (docs/slices/API-017-output.md). Rendering runs in the desktop adapter.
namespace vecto::core {
namespace {
using Refusal = std::optional<LifecycleRefusal>;
LifecycleRefusal refuse(std::string code, std::string message) { return {std::move(code), std::move(message)}; }

const ArtboardIntent* find_board(const Document& document, std::string_view id) {
  const auto& boards = document.artboards();
  const auto found = std::ranges::find_if(boards, [&](const ArtboardIntent& b) { return b.id.text() == id; });
  return found == boards.end() ? nullptr : &*found;
}
const RenderSetting* find_setting(const ArtboardIntent& board, const std::optional<std::string>& id) {
  if (!id) return active_render_setting(board);
  const auto found = std::ranges::find_if(board.render_settings, [&](const RenderSetting& s) { return s.id.text() == *id; });
  return found == board.render_settings.end() ? nullptr : &*found;
}
std::string lower_extension(const std::filesystem::path& path) {
  auto ext = path.extension().string();
  if (!ext.empty()) ext.erase(0, 1);
  std::ranges::transform(ext, ext.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  return ext;
}
// The format a still/video file extension names; nullopt when no built-in format uses it.
std::optional<OutputFormat> format_for_extension(std::string_view ext) {
  if (ext == "png") return OutputFormat::png;
  if (ext == "jpg" || ext == "jpeg") return OutputFormat::jpeg;
  if (ext == "tif" || ext == "tiff") return OutputFormat::tiff;
  if (ext == "exr") return OutputFormat::exr;
  if (ext == "svg") return OutputFormat::svg;
  if (ext == "pdf") return OutputFormat::pdf;
  if (ext == "webm" || ext == "mp4") return OutputFormat::av1;
  return std::nullopt;
}
bool extension_matches(const RasterExportPreset& preset, std::string_view ext) {
  if (ext == output_extension(preset)) return true;
  return (preset.format == OutputFormat::jpeg && ext == "jpg") || (preset.format == OutputFormat::tiff && ext == "tif");
}
}  // namespace

bool OutputPresetPatch::empty() const noexcept {
  return !format && !scale && !svg_raster_scale && !sizing && !exact_pixels && !jpeg_quality &&
      !png_compression_level && !bit_depth && !exr_full_float && !exr_compression && !container &&
      !sets_pixel_art() && !sets_sprite_sheet();
}
void OutputPresetPatch::apply(RasterExportPreset& preset) const {
  if (format) preset.format = *format;
  if (sizing) preset.sizing = *sizing;
  if (scale) preset.scale = *scale;
  if (exact_pixels) preset.exact_pixels = *exact_pixels;
  if (jpeg_quality) preset.jpeg_quality = *jpeg_quality;
  if (png_compression_level) preset.png_compression_level = *png_compression_level;
  if (bit_depth) preset.bit_depth = *bit_depth;
  if (exr_full_float) preset.exr_full_float = *exr_full_float;
  if (exr_compression) preset.exr_compression = *exr_compression;
  if (svg_raster_scale) preset.svg_raster_scale = *svg_raster_scale;
  if (container) preset.av1.container = *container;
  if (pixel_snap) preset.pixel_snap = *pixel_snap;
  if (antialiasing) preset.antialiasing = *antialiasing;
  if (upscale) preset.upscale = *upscale;
  if (sprite_sheet) preset.sprite_sheet = *sprite_sheet;
  if (sprite_columns) preset.sprite_columns = *sprite_columns;
  if (sprite_padding) preset.sprite_padding = *sprite_padding;
  // A sizing value without an explicit mode selects its mode (canonical presets keep only one).
  if (scale && !sizing) preset.sizing = OutputSizing::scale;
  if (exact_pixels && !sizing && preset.sizing == OutputSizing::scale) preset.sizing = OutputSizing::exact_width;
}
void OutputRequestPatch::apply(RenderRequestSettings& request) const {
  if (frames) request.frames = *frames;
  if (start) request.start = *start;
  if (end) request.end = *end;
  if (step) request.step = *step;
  if (collision) request.collision = *collision;
  if (filename) request.filename = *filename;
  if (channels) request.channels = *channels;
}

Refusal validate_output_destination(const std::filesystem::path& path, bool overwrite, bool* replace) {
  if (replace) *replace = false;
  const auto bytes = path.u8string();
  if (bytes.empty() || !path.is_absolute() || path != path.lexically_normal() || !path.has_filename())
    return refuse("invalid_path", "Use an absolute, normalized file path");
  if (bytes.size() > kDocumentPathBytes) return refuse("limit_exceeded", "Output paths are limited to 4096 bytes");
  std::error_code error;
  if (!std::filesystem::is_directory(path.parent_path(), error))
    return refuse("invalid_path", "The destination folder does not exist");
  const auto status = std::filesystem::symlink_status(path, error);
  if (!std::filesystem::exists(status)) return std::nullopt;
  if (!std::filesystem::is_regular_file(status))
    return refuse("invalid_path", "The path names something other than a regular file");
  if (!overwrite) return refuse("file_exists", "The destination exists; pass overwrite explicitly");
  if (replace) *replace = true;
  return std::nullopt;
}

OutputDescribeResult AutomationCommands::describe_output(std::span<const std::string> artboards) const {
  OutputDescribeResult result;
  result.state = state();
  if (!editor_.session_.document_open) { result.refusal = refuse("document_closed", "No document is open"); return result; }
  const auto& document = editor_.session_.document;
  if (artboards.size() > kOutputArtboards) { result.refusal = refuse("limit_exceeded", "Describe at most 32 artboards"); return result; }
  if (artboards.empty()) {
    for (const auto& board : document.artboards()) {
      if (result.artboards.size() == kOutputArtboards) break;
      result.artboards.push_back(&board);
    }
  }
  for (const auto& id : artboards) {
    if (const auto* board = find_board(document, id)) result.artboards.push_back(board);
    else result.refused.push_back({id, {}, "not_found"});
  }
  if (!result.refused.empty()) { result.refusal = refuse("invalid_target", "Every target must be an existing artboard"); result.artboards.clear(); }
  result.history_undo = editor_.artboards.render_settings_undo_size();
  result.history_redo = editor_.artboards.render_settings_redo_size();
  return result;
}

OutputEditReceipt AutomationCommands::edit_output(const AutomationState& expected, const OutputEditRequest& request) {
  OutputEditReceipt receipt;
  const auto finish = [&](Refusal refusal = std::nullopt) {
    receipt.refusal = std::move(refusal);
    receipt.state = state();
    return receipt;
  };
  if (auto refusal = edit_precondition(expected)) return finish(std::move(refusal));
  auto& artboards = editor_.artboards;
  if (request.kind == OutputEditKind::overwrite_confirmation) {
    const bool changed = editor_.session_.document.overwrite_sequences_without_asking() != request.overwrite_without_asking;
    const auto result = artboards.set_overwrite_sequences_without_asking(request.overwrite_without_asking);
    if (!result.ok) return finish(refuse("operation_failed", result.message));
    receipt.committed = true;
    receipt.history_recorded = changed;
    receipt.message = result.message;
    return finish();
  }
  if (request.kind != OutputEditKind::set) {
    const bool redo = request.kind == OutputEditKind::redo;
    const auto result = redo ? artboards.redo_render_settings() : artboards.undo_render_settings();
    if (!result.ok) return finish(refuse("nothing_to_" + std::string(redo ? "redo" : "undo"), result.message));
    receipt.committed = receipt.history_recorded = true;
    receipt.message = result.message;
    return finish();
  }
  if (request.artboards.empty() || request.artboards.size() > kOutputArtboards)
    return finish(refuse("limit_exceeded", "Edit 1 to 32 artboards"));
  const auto& document = editor_.session_.document;
  std::vector<ArtboardIntent> drafts;
  for (const auto& id : request.artboards) {
    const auto* board = find_board(document, id);
    const auto* setting = board ? find_setting(*board, request.setting) : nullptr;
    if (!setting) { receipt.refused.push_back({id, {}, "not_found"}); continue; }
    if (std::ranges::any_of(drafts, [&](const ArtboardIntent& d) { return d.id == board->id; })) {
      receipt.refused.push_back({id, {}, "duplicate"}); continue;
    }
    auto draft = *board;
    auto& entry = *find_render_setting(draft, setting->id);
    auto values = render_setting_values(draft, entry);
    if (request.preset) values.output_preset = *request.preset;
    request.output.apply(values.output_preset);
    values.output_preset = canonical_output_preset(values.output_preset);
    // SVG and PDF stay vector: pixel-art fields have no meaning there.
    if (request.output.sets_pixel_art() && !raster_pixel_output(values.output_preset.format)) {
      receipt.refused.push_back({id, {}, "vector_format"}); continue;
    }
    // Sprite sheets pack PNG frames only.
    if (request.output.sets_sprite_sheet() && values.output_preset.format != OutputFormat::png) {
      receipt.refused.push_back({id, {}, "png_only"}); continue;
    }
    if (request.preset_request) request.preset_request->apply(entry.request);
    request.request.apply(entry.request);
    if (!valid_render_values(values) || !valid_render_request(entry.request)) {
      receipt.refused.push_back({id, {}, "out_of_range"}); continue;
    }
    if (entry.inactive) entry.inactive = values; else set_artboard_render_values(draft, values);
    if (!valid_render_settings(draft)) { receipt.refused.push_back({id, {}, "out_of_range"}); continue; }
    drafts.push_back(std::move(draft));
  }
  if (!receipt.refused.empty()) return finish(refuse("invalid_target", "Every artboard and render setting must exist and accept the values"));
  std::vector<Uuid> changed;
  for (const auto& draft : drafts) {
    const auto* board = document.find_artboard(draft.id);
    if (!(artboard_render_values(*board) == artboard_render_values(draft)) || board->render_settings != draft.render_settings)
      changed.push_back(draft.id);
  }
  const auto result = artboards.apply_render_settings(drafts);
  if (!result.ok) return finish(refuse("operation_failed", result.message));
  receipt.changed = std::move(changed);
  receipt.committed = true;
  receipt.history_recorded = !receipt.changed.empty();  // an unchanged edit records nothing
  receipt.message = result.message;
  return finish();
}

OutputExportPlan AutomationCommands::plan_export(const AutomationState& expected, const OutputExportRequest& request) const {
  OutputExportPlan plan;
  const auto finish = [&](Refusal refusal = std::nullopt) {
    plan.refusal = std::move(refusal);
    plan.state = state();
    return plan;
  };
  if (auto refusal = lifecycle_precondition(expected)) return finish(std::move(refusal));
  const auto& document = editor_.session_.document;
  const auto* board = find_board(document, request.artboard);
  if (!board) return finish(refuse("not_found", "The artboard does not exist"));
  const auto* setting = find_setting(*board, request.setting);
  if (!setting) return finish(refuse("not_found", "The render setting does not exist on this artboard"));
  plan.artboard = board->id;
  plan.setting = setting->id;
  plan.values = render_setting_values(*board, *setting);
  auto& preset = plan.values.output_preset;
  const auto ext = lower_extension(request.path);
  if (request.kind == OutputExportKind::lottie) {
    if (!request.output.empty()) return finish(refuse("invalid_request", "Lottie export takes no output preset fields"));
    if (ext != "json") return finish(refuse("unsupported_format", "Lottie export writes a .json file"));
  } else {
    const auto override_container = request.output.container.has_value();
    request.output.apply(preset);
    if (request.kind != OutputExportKind::sequence && !request.output.format && !extension_matches(preset, ext)) {
      const auto inferred = format_for_extension(ext);
      if (!inferred) return finish(refuse("unsupported_format", "The file extension names no supported output format"));
      preset.format = *inferred;
    }
    if (preset.format == OutputFormat::av1 && !override_container && (ext == "webm" || ext == "mp4"))
      preset.av1.container = ext == "mp4" ? Av1Container::mp4 : Av1Container::webm;
    preset = canonical_output_preset(preset);
    if (!valid_output_preset(preset)) return finish(refuse("out_of_range", "The output values are outside their ranges"));
    if (request.output.sets_pixel_art() && !raster_pixel_output(preset.format))
      return finish(refuse("vector_format", "Pixel snap, anti-aliasing and upscale apply to raster formats only"));
    if (request.output.sets_sprite_sheet() && preset.format != OutputFormat::png)
      return finish(refuse("png_only", "Sprite sheets pack PNG frames only"));
    const bool video = video_output_format(preset.format);
    if (video != (request.kind == OutputExportKind::video))
      return finish(refuse("unsupported_format", video ? "Video formats export with kind video"
                                                       : "Video export needs an AV1 or FFmpeg video format"));
    if (request.kind != OutputExportKind::sequence && !extension_matches(preset, ext))
      return finish(refuse("unsupported_format", "The file extension does not match the output format"));
  }
  const auto& timeline = plan.values.timeline;
  if (request.kind == OutputExportKind::still) {
    plan.frame = request.frame.value_or(editor_.timeline_.current_frame);
    plan.start = plan.end = plan.frame;
  } else if (request.kind != OutputExportKind::lottie) {
    plan.start = request.start.value_or(timeline.playback_start);
    plan.end = request.end.value_or(timeline.playback_end);
    plan.step = request.step;
    if (plan.start > plan.end) return finish(refuse("out_of_range", "The frame range needs start <= end"));
    if (plan.step < 1 || (request.kind == OutputExportKind::video && plan.step != 1))
      return finish(refuse("out_of_range", "Step is a positive integer (1 for video)"));
    const auto frames = (static_cast<std::int64_t>(plan.end) - plan.start) / plan.step + 1;
    // One video is one file however long it is; a sequence lists every file in its job record.
    if (request.kind == OutputExportKind::sequence && frames > static_cast<std::int64_t>(kOutputExportFrames))
      return finish(refuse("limit_exceeded", "A sequence export job renders at most " + std::to_string(kOutputExportFrames) +
                                                 " frames; split the range into several jobs"));
    plan.frame = plan.start;
  }
  plan.destination = request.path;
  if (request.kind == OutputExportKind::sequence) {
    const auto bytes = request.path.u8string();
    std::error_code error;
    if (bytes.empty() || !request.path.is_absolute() || request.path != request.path.lexically_normal() ||
        !request.path.has_filename())
      return finish(refuse("invalid_path", "Use an absolute, normalized file prefix"));
    if (bytes.size() > kDocumentPathBytes - 32) return finish(refuse("limit_exceeded", "Output paths are limited to 4096 bytes"));
    if (!std::filesystem::is_directory(request.path.parent_path(), error))
      return finish(refuse("invalid_path", "The destination folder does not exist"));
  } else if (auto refusal = validate_output_destination(request.path, request.overwrite, &plan.replace)) {
    return finish(std::move(refusal));
  }
  return finish();
}
}  // namespace vecto::core
