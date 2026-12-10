#pragma once
// API-018 images and media (docs/slices/API-018-media.md): validation of explicit source files, the commits
// of sources the desktop prepared off the editor thread (ImageCommands::place_images/replace_images and
// CreationCommands::import_svg through API-006's creation context), Reset to Native Size on explicit
// targets and a describe of media objects. API-035 (docs/slices/API-035-scenes.md) adds glTF scenes (the
// same Place/Relink pipeline) and Alembic references (CameraCommands::place_alembic/replace_alembic,
// ReferenceCommands::apply_reference_changes). Nothing here reads file contents.
#include "vecto/core/alembic_intent.hpp"
#include "vecto/core/automation_commands.hpp"
#include "vecto/core/image_intent.hpp"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace vecto::core {
struct GroupIntent;
inline constexpr std::size_t kMediaFiles = 16, kMediaTargets = 64;
inline constexpr std::uintmax_t kMediaSvgBytes = 64ULL * 1024 * 1024;
// Gaussian Splat captures: GaussianSplatLimits::splats (16M) at up to 488 bytes per splat.
inline constexpr std::uintmax_t kMediaSplatBytes = 8ULL * 1024 * 1024 * 1024;
// glTF files may carry KHR_gaussian_splatting data, which the splat objects stream, so the
// file may be as large as a capture; the importer still limits the bytes it reads itself
// (GltfImportLimits::file_bytes). The Alembic reader's limit is ReadLimits::bytes.
inline constexpr std::uintmax_t kMediaSceneBytes = kMediaSplatBytes, kMediaAlembicBytes = 256ULL * 1024 * 1024;

enum class MediaFileKind { image, video, audio, svg, photoshop, scene, alembic, splat };
// By lower-case extension (File › Place's filter plus Import Alembic's, without recording takes and .svgz).
[[nodiscard]] std::optional<MediaFileKind> media_file_kind(const std::filesystem::path&);
// Absolute, normalized, bounded path naming an existing regular file (not a link) of a supported kind
// within the source size limits; `kind` receives its kind.
[[nodiscard]] std::optional<LifecycleRefusal> validate_media_source(const std::filesystem::path&,
                                                                    MediaFileKind* kind = nullptr);
// Whether SVG text links anything outside itself: an href that is neither a #fragment nor a data: URI.
[[nodiscard]] bool svg_links_external_files(std::string_view text);
// Whether every file a glTF source read (GltfSource::dependencies) lies in the named file's folder or below it.
[[nodiscard]] bool gltf_dependencies_contained(const std::filesystem::path& file,
                                               std::span<const std::string> dependencies);

struct MediaPlaceRequest final {
  std::vector<std::filesystem::path> files;
  CreateRequest context;  // mode, references, primary, animation (kind unused)
  bool reference{};       // Place Reference (media only)
  std::optional<std::string> name;
};
enum class MediaEditKind { relink, update, reset_native_size, interpret, single_frame };
struct MediaEditRequest final {
  MediaEditKind kind{MediaEditKind::relink};
  std::vector<std::string> targets;
  std::filesystem::path file;  // relink
  // interpret: the inspector's Interpretation and Alpha; unset keeps each target's value.
  std::optional<ImageInputSpace> input_space;
  std::optional<ImageAlpha> alpha;
  std::optional<std::string> pass;  // interpret: an EXR render pass (ImageIntent::pass)
  // interpret: the inspector's Frame Rate and Missing Frames of an image sequence.
  std::optional<double> sequence_rate;
  std::optional<ImageSequenceMissing> sequence_missing;
};
struct MediaPlan final {
  std::optional<LifecycleRefusal> refusal;
  std::vector<PropertyTargetRefusal> refused;
  std::vector<MediaFileKind> kinds;  // place: one per file
  std::vector<Uuid> targets;         // edits: resolved targets
  bool alembic{};                    // edits: the targets are ABC References
  AutomationState state;
};
struct MediaEditReceipt final {
  std::optional<LifecycleRefusal> refusal;
  std::vector<PropertyTargetRefusal> refused;
  std::vector<Uuid> changed;
  bool committed{}, history_recorded{};
  std::string label;
  AutomationState state;
};

enum class MediaObjectKind { image, video, audio, scene, scan, alembic, splat };
struct MediaDescription final {
  const ImageIntent* image{};  // valid until the next document edit; null for an ABC Reference
  const GroupIntent* alembic{};               // ABC Reference root
  std::vector<const GroupIntent*> proxies;    // its camera/transform proxies, source order
  MediaObjectKind kind{MediaObjectKind::image};
  bool embedded{}, exists{};
  std::optional<std::uint32_t> native_width, native_height;
  std::string status, message;  // ready | pending | error
};
struct MediaDescribeResult final {
  std::optional<LifecycleRefusal> refusal;
  std::vector<PropertyTargetRefusal> refused;
  std::vector<MediaDescription> media;
  bool truncated{};
  AutomationState state;
};
[[nodiscard]] MediaObjectKind media_object_kind(const ImageIntent&) noexcept;
}  // namespace vecto::core
