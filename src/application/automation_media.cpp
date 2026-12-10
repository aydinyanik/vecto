#include "vecto/core/render_pass_placement.hpp"
#include "vecto/core/automation_media.hpp"
#include "vecto/core/camera_commands.hpp"
#include "vecto/core/creation_commands.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/image_commands.hpp"
#include "vecto/core/gltf_source.hpp"
#include "vecto/core/group_intent.hpp"
#include "vecto/core/image_limits.hpp"
#include "vecto/core/reference_commands.hpp"
#include "vecto/core/session_commands.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <system_error>
#include <unordered_map>

// API-018: explicit media sources, commits of desktop-prepared sources through the desktop's own commands
// and a describe of media objects (docs/slices/API-018-media.md). File reads and decoding stay in the
// desktop adapter's worker; nothing here opens a file.
namespace vecto::core {
namespace {
using Refusal = std::optional<LifecycleRefusal>;
LifecycleRefusal refuse(std::string code, std::string message) { return {std::move(code), std::move(message)}; }

std::string lower_extension(const std::filesystem::path& path) {
  auto ext = path.extension().string();
  std::ranges::transform(ext, ext.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  return ext;
}
std::unordered_map<std::string_view, Uuid> node_ids(const Document& document) {
  std::unordered_map<std::string_view, Uuid> nodes;
  for (const auto& id : document.visible_order()) nodes.emplace(id.text(), id);
  return nodes;
}
bool sequence(const ImageIntent& image) {
  return image.video && image.video->editorial && image.video->editorial->sequence.has_value();
}
std::filesystem::path utf8_path(std::string_view text) {
  return std::filesystem::path(std::u8string(text.begin(), text.end()));
}
bool artwork_kind(MediaFileKind kind) {
  return kind == MediaFileKind::svg || kind == MediaFileKind::photoshop || kind == MediaFileKind::alembic;
}
}  // namespace

std::optional<MediaFileKind> media_file_kind(const std::filesystem::path& path) {
  const auto ext = lower_extension(path);
  static constexpr std::array<std::string_view, 8> stills{".png", ".jpg", ".jpeg", ".exr", ".tga", ".dds", ".tif",
                                                          ".tiff"};
  static constexpr std::array<std::string_view, 13> videos{".webm", ".mp4", ".mov", ".mkv", ".avi", ".ivf", ".m4v",
                                                           ".ogv", ".mpeg", ".mpg", ".mxf", ".mts", ".m2ts"};
  static constexpr std::array<std::string_view, 6> audio{".wav", ".wave", ".flac", ".ogg", ".oga", ".opus"};
  if (std::ranges::find(stills, ext) != stills.end()) return MediaFileKind::image;
  if (std::ranges::find(videos, ext) != videos.end()) return MediaFileKind::video;
  if (std::ranges::find(audio, ext) != audio.end()) return MediaFileKind::audio;
  if (ext == ".svg") return MediaFileKind::svg;
  if (ext == ".psd" || ext == ".psb") return MediaFileKind::photoshop;
  if (ext == ".gltf" || ext == ".glb") return MediaFileKind::scene;
  if (ext == ".ply" || ext == ".spz" || ext == ".splat") return MediaFileKind::splat;
  if (ext == ".abc") return MediaFileKind::alembic;
  return std::nullopt;
}

Refusal validate_media_source(const std::filesystem::path& path, MediaFileKind* kind) {
  const auto bytes = path.u8string();
  if (bytes.empty() || !path.is_absolute() || path != path.lexically_normal() || !path.has_filename())
    return refuse("invalid_path", "Use an absolute, normalized file path");
  if (bytes.size() > kDocumentPathBytes) return refuse("limit_exceeded", "Source paths are limited to 4096 bytes");
  const auto found = media_file_kind(path);
  if (!found)
    return refuse("unsupported_format",
                  "Place accepts still images, video, audio, glTF scenes, Alembic, SVG and Photoshop files");
  std::error_code error;
  const auto status = std::filesystem::symlink_status(path, error);
  if (!std::filesystem::exists(status)) return refuse("not_found", "The source file does not exist");
  if (!std::filesystem::is_regular_file(status))
    return refuse("invalid_path", "The path names something other than a regular file");
  const auto size = std::filesystem::file_size(path, error);
  if (error || size == 0) return refuse("unsupported_content", "The source file is empty or unreadable");
  const auto [limit, message] = *found == MediaFileKind::svg ? std::pair{kMediaSvgBytes, "SVG files are limited to 64 MiB"}
      : *found == MediaFileKind::scene ? std::pair{kMediaSceneBytes, "glTF files are limited to 8 GiB"}
      : *found == MediaFileKind::alembic ? std::pair{kMediaAlembicBytes, "Alembic files are limited to 256 MiB"}
      : *found == MediaFileKind::splat ? std::pair{kMediaSplatBytes, "Gaussian Splat files are limited to 8 GiB"}
      : std::pair{std::uintmax_t{image_limits::source_bytes}, "Source files are limited to 1152 MiB"};
  // Larger still images and Photoshop documents are read from their file where they lie.
  const bool from_disk = *found == MediaFileKind::image || *found == MediaFileKind::photoshop;
  if (size > limit && !from_disk) return refuse("limit_exceeded", message);
  if (kind) *kind = *found;
  return std::nullopt;
}

bool svg_links_external_files(std::string_view text) {
  const auto space = [&](std::size_t& i) { while (i < text.size() && std::isspace(static_cast<unsigned char>(text[i]))) ++i; };
  for (auto at = text.find("href"); at != std::string_view::npos; at = text.find("href", at + 4)) {
    auto i = at + 4;
    space(i);
    if (i >= text.size() || text[i] != '=') continue;
    ++i; space(i);
    if (i >= text.size() || (text[i] != '"' && text[i] != '\'')) return true;  // unquoted: not provably local
    const auto quote = text[i++];
    space(i);
    const auto end = text.find(quote, i);
    if (end == std::string_view::npos) return true;
    std::string value(text.substr(i, std::min<std::size_t>(end - i, 5)));
    std::ranges::transform(value, value.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (!value.starts_with('#') && value != "data:") return true;
  }
  return false;
}

bool gltf_dependencies_contained(const std::filesystem::path& file, std::span<const std::string> dependencies) {
  const auto folder = file.parent_path().lexically_normal();
  for (const auto& dependency : dependencies) {
    const auto path = utf8_path(dependency).lexically_normal();
    if (!path.is_absolute()) return false;
    const auto relative = path.lexically_relative(folder);
    if (relative.empty() || *relative.begin() == "..") return false;
  }
  return true;
}

MediaObjectKind media_object_kind(const ImageIntent& image) noexcept {
  if (image.gltf) return MediaObjectKind::scene;
  if (image.splat) return MediaObjectKind::splat;
  if (image.streamed && !image.video) return MediaObjectKind::scan;
  if (is_editorial_audio(image)) return MediaObjectKind::audio;
  return image.video ? MediaObjectKind::video : MediaObjectKind::image;
}

MediaDescribeResult AutomationCommands::describe_media(std::span<const std::string> targets) const {
  MediaDescribeResult result;
  result.state = state();
  if (!editor_.session_.document_open) { result.refusal = refuse("document_closed", "No document is open"); return result; }
  if (targets.size() > kMediaTargets) { result.refusal = refuse("limit_exceeded", "Describe at most 64 targets"); return result; }
  const auto& document = editor_.session_.document;
  // API-035: ABC References describe alongside the raster media (kind `alembic`).
  struct Entry { const ImageIntent* image{}; const GroupIntent* alembic{}; };
  std::vector<Entry> entries;
  if (targets.empty()) {
    for (const auto& image : document.raster.images()) entries.push_back({&image, nullptr});
    for (const auto& group : document.groups()) if (group.alembic) entries.push_back({nullptr, &group});
    if (entries.size() > kMediaTargets) { entries.resize(kMediaTargets); result.truncated = true; }
  } else {
    const auto nodes = node_ids(document);
    for (const auto& text : targets) {
      const auto found = nodes.find(text);
      const auto* image = found == nodes.end() ? nullptr : document.raster.find_image(found->second);
      const auto* group = found == nodes.end() || image ? nullptr : document.find_group(found->second);
      if (image) entries.push_back({image, nullptr});
      else if (group && group->alembic) entries.push_back({nullptr, group});
      else result.refused.push_back({text, {}, found == nodes.end() ? "not_found" : "not_media"});
    }
    if (!result.refused.empty()) {
      result.refusal = refuse("refused_targets", "One or more targets are not media objects");
      return result;
    }
  }
  const auto& displayed = editor_.session.displayed_document();
  for (const auto& entry : entries) {
    MediaDescription item;
    std::error_code error;
    if (entry.alembic) {
      const auto& reference = *entry.alembic->alembic;
      item.alembic = entry.alembic; item.kind = MediaObjectKind::alembic;
      item.exists = std::filesystem::is_regular_file(utf8_path(reference.locator), error);
      for (const auto& group : document.groups())
        if (group.alembic_proxy && group.alembic_proxy->reference == entry.alembic->id) item.proxies.push_back(&group);
      item.status = reference.source ? "ready" : "pending";
      for (const auto* proxy : item.proxies)
        if (const auto diagnostic = displayed.alembic_diagnostic(proxy->id); !diagnostic.empty()) {
          item.status = "error"; item.message = std::string(diagnostic); break;
        }
      result.media.push_back(std::move(item));
      continue;
    }
    const auto* image = entry.image;
    item.image = image; item.kind = media_object_kind(*image);
    const auto path = utf8_path(image->locator);
    item.embedded = !path.is_absolute();
    item.exists = !item.embedded && std::filesystem::is_regular_file(path, error);
    const auto pixels = editor_.evaluation_.image_pixels(*image);
    if (pixels && pixels->width && pixels->height) {
      item.native_width = pixels->width; item.native_height = pixels->height;
    }
    if (item.kind == MediaObjectKind::audio) item.status = image->audio_error.empty() ? "ready" : "error";
    else if (item.kind == MediaObjectKind::splat) item.status = image->splat_source ? "ready" : "pending";
    else if (!pixels) item.status = "pending";
    else if (!pixels->width && !pixels->status.empty()) { item.status = "error"; item.message = pixels->status; }
    else {
      item.status = "ready";
      // A decoder note on an image that still draws, as the inspector shows it.
      if (pixels->status != image->interpretation) item.message = pixels->status;
    }
    if (item.kind == MediaObjectKind::audio) item.message = image->audio_error;
    result.media.push_back(std::move(item));
  }
  return result;
}

MediaPlan AutomationCommands::plan_media_place(const AutomationState& expected, const MediaPlaceRequest& request) const {
  MediaPlan plan;
  const auto finish = [&](Refusal refusal = std::nullopt) { plan.refusal = std::move(refusal); plan.state = state(); return plan; };
  if (auto refusal = edit_precondition(expected)) return finish(std::move(refusal));
  if (request.files.empty() || request.files.size() > kMediaFiles)
    return finish(refuse("limit_exceeded", "Place 1 to 16 files per call"));
  const auto mode = request.context.mode;
  if (mode == CreationMode::selection_aware)
    return finish(refuse("invalid_request", "Place uses normal, child, parent or sibling insertion"));
  if (request.context.references.size() > kCreationReferences)
    return finish(refuse("limit_exceeded", "Name at most 256 references"));
  if (mode == CreationMode::normal && !request.context.references.empty())
    return finish(refuse("invalid_request", "Normal placement takes no references"));
  if (mode != CreationMode::normal && request.context.references.empty())
    return finish(refuse("invalid_request", "Child, parent and sibling placement need references"));
  const auto nodes = node_ids(editor_.session_.document);
  for (const auto& text : request.context.references) {
    const auto found = nodes.find(text);
    if (found == nodes.end()) plan.refused.push_back({text, {}, "not_found"});
    else if (editor_.session_.document.effective_lock(found->second, LockScope::hierarchy))
      plan.refused.push_back({text, {}, "locked"});
  }
  if (!plan.refused.empty())
    return finish(refuse("refused_targets", "One or more references cannot be used; nothing changed"));
  for (const auto& file : request.files) {
    MediaFileKind kind{};
    if (auto refusal = validate_media_source(file, &kind)) {
      plan.refused.push_back({std::string(reinterpret_cast<const char*>(file.u8string().c_str())), {}, refusal->code});
      if (request.files.size() == 1) return finish(std::move(refusal));
      continue;
    }
    plan.kinds.push_back(kind);
  }
  if (!plan.refused.empty()) return finish(refuse("refused_targets", "One or more files cannot be placed; nothing changed"));
  const bool artwork = std::ranges::any_of(plan.kinds, artwork_kind);
  if (artwork && plan.kinds.size() != 1)
    return finish(refuse("invalid_request", "Import one SVG, Photoshop or Alembic document per call"));
  if (artwork && request.reference) return finish(refuse("invalid_request", "Place Reference takes media files"));
  if (plan.kinds.front() == MediaFileKind::alembic && request.name)
    return finish(refuse("invalid_request", "Import Alembic names its reference ABC Reference; rename it afterwards"));
  return finish();
}

MediaPlan AutomationCommands::plan_media_edit(const AutomationState& expected, const MediaEditRequest& request) const {
  MediaPlan plan;
  const auto finish = [&](Refusal refusal = std::nullopt) { plan.refusal = std::move(refusal); plan.state = state(); return plan; };
  if (auto refusal = edit_precondition(expected)) return finish(std::move(refusal));
  if (request.targets.empty() || request.targets.size() > kMediaTargets)
    return finish(refuse("limit_exceeded", "Name 1 to 64 targets"));
  std::optional<MediaFileKind> file_kind;
  const bool sequence_setting = request.sequence_rate || request.sequence_missing;
  if (request.kind == MediaEditKind::interpret && !request.input_space && !request.alpha && !request.pass && !sequence_setting)
    return finish(refuse("invalid_request", "Interpret takes input_space, alpha, pass_name, sequence_rate, missing_frames or several"));
  if (sequence_setting && request.kind != MediaEditKind::interpret)
    return finish(refuse("invalid_request", "sequence_rate and missing_frames belong to interpret"));
  if (request.sequence_rate && (!std::isfinite(*request.sequence_rate) || *request.sequence_rate < 1 || *request.sequence_rate > 240))
    return finish(refuse("invalid_request", "sequence_rate is 1 to 240 frames per second"));
  if (request.pass && (request.kind != MediaEditKind::interpret || !valid_image_pass_name(*request.pass)))
    return finish(refuse("invalid_request", "pass_name is a 1-255 byte render pass name"));
  if (request.kind == MediaEditKind::relink) {
    MediaFileKind kind{};
    if (auto refusal = validate_media_source(request.file, &kind)) return finish(std::move(refusal));
    if (kind == MediaFileKind::svg || kind == MediaFileKind::photoshop)
      return finish(refuse("unsupported_format", "Relink takes a still image, video, audio, glTF or Alembic file"));
    plan.kinds.push_back(kind);
    file_kind = kind;
  }
  const auto& document = editor_.session_.document;
  const auto nodes = node_ids(document);
  // API-035: ABC References relink/reload only together and only to Alembic files; glTF scenes only to glTF files.
  const auto first = request.targets.empty() ? nodes.end() : nodes.find(request.targets.front());
  const auto* first_group = first == nodes.end() ? nullptr : document.find_group(first->second);
  plan.alembic = file_kind ? *file_kind == MediaFileKind::alembic : first_group && first_group->alembic.has_value();
  for (const auto& text : request.targets) {
    const auto found = nodes.find(text);
    const auto* image = found == nodes.end() ? nullptr : document.raster.find_image(found->second);
    const auto* group = found == nodes.end() || image ? nullptr : document.find_group(found->second);
    if (group && group->alembic) {
      const auto code = [&]() -> const char* {
        if (std::ranges::find(plan.targets, group->id) != plan.targets.end()) return "duplicate";
        if (document.effective_lock(group->id, LockScope::full_branch)) return "locked";
        if (!plan.alembic || request.kind == MediaEditKind::reset_native_size) return "not_applicable";
        return nullptr;
      }();
      if (code) plan.refused.push_back({text, {}, code});
      else plan.targets.push_back(group->id);
      continue;
    }
    const auto code = [&]() -> const char* {
      if (found == nodes.end()) return "not_found";
      if (!image) return "not_media";
      if (std::ranges::find(plan.targets, image->id) != plan.targets.end()) return "duplicate";
      if (document.effective_lock(image->id, LockScope::full_branch)) return "locked";
      const auto kind = media_object_kind(*image);
      if (plan.alembic || kind == MediaObjectKind::scan) return "not_applicable";
      if (sequence(*image)) {
        // PASS-002: a sequence reads again, changes pass, rate and missing-frame mode, or becomes a
        // still; its pass's color settings stay as placed and a new folder needs Relink in the inspector.
        const bool editable = request.kind == MediaEditKind::update || request.kind == MediaEditKind::single_frame ||
            (request.kind == MediaEditKind::interpret && !request.input_space && !request.alpha);
        if (!editable) return "not_applicable";
      } else {
        if (request.kind == MediaEditKind::single_frame || sequence_setting) return "not_applicable";
        // Interpretation applies to stills, as the inspector's controls do.
        if (request.kind == MediaEditKind::interpret && kind != MediaObjectKind::image) return "not_applicable";
      }
      if ((kind == MediaObjectKind::scene || kind == MediaObjectKind::splat) && request.kind == MediaEditKind::reset_native_size)
        return "not_applicable";
      if (file_kind && (kind == MediaObjectKind::scene) != (*file_kind == MediaFileKind::scene)) return "not_applicable";
      if (file_kind && (kind == MediaObjectKind::splat) != (*file_kind == MediaFileKind::splat)) return "not_applicable";
      if (request.kind == MediaEditKind::reset_native_size && kind == MediaObjectKind::audio) return "not_applicable";
      if (request.kind == MediaEditKind::update &&
          !std::filesystem::path(std::u8string(image->locator.begin(), image->locator.end())).is_absolute())
        return "not_applicable";  // embedded sources have no file to reread
      if (request.kind == MediaEditKind::reset_native_size) {
        const auto pixels = editor_.evaluation_.image_pixels(*image);
        if (!pixels || !pixels->width || !pixels->height) return "source_unavailable";
      }
      return nullptr;
    }();
    if (code) plan.refused.push_back({text, {}, code});
    else plan.targets.push_back(image->id);
  }
  if (!plan.refused.empty()) return finish(refuse("refused_targets", "One or more targets cannot be edited; nothing changed"));
  return finish();
}

HierarchyReceipt AutomationCommands::place_media(const AutomationState& expected, const MediaPlaceRequest& request,
                                                 std::vector<ImageIntent> prepared) {
  return place_media(expected, request, std::move(prepared), {});
}

HierarchyReceipt AutomationCommands::place_media(const AutomationState& expected, const MediaPlaceRequest& request,
                                                 std::vector<ImageIntent> prepared,
                                                 std::vector<RenderPassPlacement> render_passes) {
  if (prepared.empty() && render_passes.empty()) {
    HierarchyReceipt receipt;
    receipt.refusal = refuse("invalid_request", "Nothing was prepared");
    receipt.state = state();
    return receipt;
  }
  return create_in_context(expected, request.context, false, [&](CreationMode mode) {
    return editor_.images.place_images(std::move(prepared), mode, request.reference, std::move(render_passes));
  });
}

HierarchyReceipt AutomationCommands::import_media(const AutomationState& expected, const MediaPlaceRequest& request,
                                                  const application::SvgArtwork& artwork, bool photoshop) {
  return create_in_context(expected, request.context, false, [&](CreationMode mode) {
    return editor_.creation.import_svg(artwork, false, mode, photoshop ? "Place Photoshop Layers" : "Import SVG");
  });
}

MediaEditReceipt AutomationCommands::use_single_render_pass(
    const AutomationState& expected, const std::vector<std::pair<std::string, std::string>>& targets) {
  MediaEditReceipt receipt;
  const auto finish = [&](Refusal refusal = std::nullopt) { receipt.refusal = std::move(refusal); receipt.state = state(); return receipt; };
  if (auto refusal = edit_precondition(expected)) return finish(std::move(refusal));
  if (targets.empty() || targets.size() > kMediaTargets) return finish(refuse("limit_exceeded", "Name 1 to 64 targets"));
  if (std::ranges::any_of(targets, [](const auto& target) { return !valid_image_pass_name(target.second); }))
    return finish(refuse("invalid_request", "pass_name is a 1-255 byte render pass name"));
  const auto& document = editor_.session_.document;
  const auto nodes = node_ids(document);
  std::vector<std::pair<Uuid, std::string>> groups;
  for (const auto& [text, pass] : targets) {
    const auto found = nodes.find(text);
    const auto code = [&]() -> const char* {
      if (found == nodes.end()) return "not_found";
      if (std::ranges::any_of(groups, [&](const auto& group) { return group.first == found->second; })) return "duplicate";
      if (render_pass_group_images(document, found->second).empty()) return "not_applicable";
      if (document.effective_lock(found->second, LockScope::hierarchy)) return "locked";
      return nullptr;
    }();
    if (code) receipt.refused.push_back({text, {}, code});
    else groups.emplace_back(found->second, pass);
  }
  if (!receipt.refused.empty())
    return finish(refuse("refused_targets", "One or more targets are not Render Passes groups; nothing changed"));
  const auto history = editor_.session_.history_revision;
  const auto result = editor_.creation.use_single_render_pass(groups);
  if (!result.ok) return finish(refuse("operation_failed", result.message));
  receipt.committed = receipt.history_recorded = editor_.session_.history_revision != history;
  if (receipt.committed) {
    receipt.changed = editor_.session_.selection.ordered;
    receipt.label = std::string(editor_.session.undo_label());
  }
  return finish();
}

MediaEditReceipt AutomationCommands::edit_media(const AutomationState& expected, const MediaEditRequest& request) {
  return edit_media(expected, request, {});
}

MediaEditReceipt AutomationCommands::edit_media(const AutomationState& expected, const MediaEditRequest& request,
                                                std::vector<ImageIntent> prepared) {
  MediaEditReceipt receipt;
  const auto finish = [&](Refusal refusal = std::nullopt) { receipt.refusal = std::move(refusal); receipt.state = state(); return receipt; };
  auto plan = plan_media_edit(expected, request);
  if (plan.refusal) {
    receipt.refused = std::move(plan.refused);
    return finish(std::move(plan.refusal));
  }
  if (plan.alembic) return finish(refuse("invalid_request", "ABC References take a prepared Alembic source"));
  const auto& document = editor_.session_.document;
  if (request.kind == MediaEditKind::reset_native_size) {
    for (const auto& id : plan.targets) {
      auto image = *document.raster.find_image(id);
      const auto pixels = editor_.evaluation_.image_pixels(image);
      image.width = pixels->width; image.height = pixels->height;
      prepared.push_back(std::move(image));
    }
  }
  if (prepared.empty() || prepared.size() > kMediaTargets) return finish(refuse("invalid_request", "Nothing was prepared"));
  for (const auto& image : prepared)
    if (!document.raster.find_image(image.id)) return finish(refuse("not_found", "A prepared target no longer exists"));
  const auto history = editor_.session_.history_revision;
  const auto label = request.kind == MediaEditKind::relink ? "Relink Image"
      : request.kind == MediaEditKind::update ? "Update Image"
      : request.kind == MediaEditKind::single_frame ? "Single Frame"
      : request.kind == MediaEditKind::interpret ? (request.sequence_rate ? "Sequence Frame Rate"
          : request.sequence_missing ? "Sequence Missing Frames"
          : request.pass && !request.alpha && !request.input_space ? "Assign Image Pass"
          : request.alpha && !request.input_space ? "Assign Image Alpha" : "Assign Image Interpretation")
      : "Reset Image to Native Size";
  for (const auto& image : prepared) receipt.changed.push_back(image.id);
  const auto result = editor_.images.replace_images(std::move(prepared), label);
  if (!result.ok) { receipt.changed.clear(); return finish(refuse("operation_failed", result.message)); }
  receipt.committed = receipt.history_recorded = editor_.session_.history_revision != history;
  if (!receipt.committed) receipt.changed.clear();
  else receipt.label = std::string(editor_.session.undo_label());
  return finish();
}

HierarchyReceipt AutomationCommands::place_alembic(const AutomationState& expected, const MediaPlaceRequest& request,
                                                   AlembicReferenceIntent prepared) {
  return create_in_context(expected, request.context, false, [&](CreationMode mode) {
    return editor_.cameras.place_alembic(std::move(prepared), mode);
  });
}

MediaEditReceipt AutomationCommands::edit_alembic(const AutomationState& expected, const MediaEditRequest& request,
                                                  std::vector<std::pair<Uuid, AlembicReferenceIntent>> prepared) {
  MediaEditReceipt receipt;
  const auto finish = [&](Refusal refusal = std::nullopt) { receipt.refusal = std::move(refusal); receipt.state = state(); return receipt; };
  auto plan = plan_media_edit(expected, request);
  if (plan.refusal) {
    receipt.refused = std::move(plan.refused);
    return finish(std::move(plan.refusal));
  }
  if (!plan.alembic || prepared.size() != plan.targets.size())
    return finish(refuse("invalid_request", "Nothing was prepared for these ABC References"));
  for (const auto& [id, source] : prepared)
    if (std::ranges::find(plan.targets, id) == plan.targets.end())
      return finish(refuse("not_found", "A prepared target no longer exists"));
  const auto history = editor_.session_.history_revision;
  std::vector<Uuid> changed;
  for (const auto& item : prepared) changed.push_back(item.first);
  // The inspector: one selected reference reloads/relinks through replace_alembic, several through the
  // references' batch (one step either way).
  ActionResult result;
  if (prepared.size() == 1) {
    result = editor_.cameras.replace_alembic(prepared.front().first, std::move(prepared.front().second));
  } else {
    ReferenceChanges changes;
    changes.alembic = std::move(prepared);
    result = editor_.references.apply_reference_changes(
        std::move(changes), request.kind == MediaEditKind::relink ? "Relink Alembic references" : "Reload Alembic references");
  }
  if (!result.ok) return finish(refuse("operation_failed", result.message));
  receipt.committed = receipt.history_recorded = editor_.session_.history_revision != history;
  if (receipt.committed) { receipt.changed = std::move(changed); receipt.label = std::string(editor_.session.undo_label()); }
  return finish();
}
}  // namespace vecto::core
