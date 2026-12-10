#pragma once
// API-019 swatches and the asset library (docs/slices/API-019-libraries.md): a side-effect free describe of the
// document's swatches, swatch edits through the desktop's SwatchCommands over explicit swatches and explicit
// appearance entries (never the panel's last active Fill/Stroke), ASE import/export of explicit files, and the
// document commits of desktop-prepared native library assets (Save Selection to Library, Insert Native Asset).
#include "vecto/core/automation_commands.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/swatch.hpp"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace vecto::application { struct NativeAsset; }
namespace vecto::core {
class AssetLibraryEdit;
inline constexpr std::size_t kSwatchTargets = 64, kSwatchDescribed = 512, kSwatchStops = 256, kSwatchUsedBy = 16,
                             kSwatchDocumentColors = 64, kSwatchNameBytes = 256, kLibraryRoots = 64;
inline constexpr std::uintmax_t kSwatchAseBytes = 16ULL * 1024 * 1024;

struct SwatchDescription final {
  const SwatchIntent* swatch{};  // valid until the next document edit
  std::size_t index{}, uses{};
  std::vector<Uuid> used_by;  // at most kSwatchUsedBy
  bool animated{};
};
struct SwatchDescribeResult final {
  std::optional<LifecycleRefusal> refusal;
  std::vector<PropertyTargetRefusal> refused;
  std::vector<SwatchDescription> swatches;
  std::vector<const SwatchGroupIntent*> groups;
  std::vector<Color> recent, document_colors;
  bool truncated{};
  AutomationState state;
};

enum class SwatchEditKind {
  create, create_group, rename, rename_group, collapse_group, duplicate, move, remove, remove_group, set_type, edit,
  apply, make_unique, replace, convert, sort, import_ase, export_ase, link_colors
};
// An appearance entry colour (`stop` empty) or one of its gradient stop colours.
struct SwatchEntryRef final {
  std::string target, entry, stop;
};
struct SwatchEditRequest final {
  SwatchEditKind kind{SwatchEditKind::create};
  std::vector<std::string> swatches;  // edit/remove: 1-64; other swatch kinds: exactly one (replace: from)
  std::string group;                  // create/move (empty: ungrouped), group kinds
  std::string name;                   // create/create_group/rename/rename_group/convert
  std::string to;                     // replace
  SwatchType type{SwatchType::global};
  std::optional<Color> color;         // create/edit/convert
  std::vector<GradientStop> stops;    // create/edit of a gradient (ids ignored on create)
  std::optional<std::size_t> index;   // move
  bool flag{};                        // collapse_group: collapsed; remove_group: delete members; export: overwrite
  std::vector<SwatchEntryRef> entries;  // apply/make_unique; link_colors: the source first, then the targets
  SwatchApplyMode mode{SwatchApplyMode::automatic};
  SwatchSort sort{SwatchSort::hue};
  std::filesystem::path path;         // import_ase/export_ase
};
struct SwatchEditReceipt final {
  std::optional<LifecycleRefusal> refusal;
  std::vector<PropertyTargetRefusal> refused;
  std::vector<Uuid> created;
  bool committed{}, history_recorded{};
  std::string label, message;
  std::size_t exported{}, skipped_gradients{}, animated{}, translucent{}, bytes{};  // export_ase
  AutomationState state;
};

// An absolute, normalized, bounded path to an existing regular `.ase` file within kSwatchAseBytes.
[[nodiscard]] std::optional<LifecycleRefusal> validate_ase_source(const std::filesystem::path&);

// Setup preset inputs (docs/plans/setup-presets.md section 4): each default is an object inside the saved targets.
struct LibrarySaveInput final {
  std::string name;
  std::vector<std::string> defaults;
  bool referenced{}, required{}, collection{};
  std::vector<std::string> accepted_kinds{};
};
struct LibraryPlannedInput final {
  Uuid id;
  std::string name;
  std::vector<Uuid> defaults;
  bool referenced{}, required{}, collection{};
  std::vector<std::string> accepted_kinds{};
};
// Apply Setup Preset: an asset input id and existing objects; empty optional inputs keep defaults.
struct LibraryInputAssignment final {
  std::string input;
  std::vector<std::string> objects;
};
struct LibrarySaveRequest final {
  std::vector<std::string> targets;  // hierarchy roots on one artboard
  std::vector<LibrarySaveInput> inputs;
  // API-042 Save Pose to Library: a Poses tag and one of its poses instead of targets (the root is the tag's owner).
  std::string pose_tag, pose;
};
struct LibrarySavePlan final {
  std::optional<LifecycleRefusal> refusal;
  std::vector<PropertyTargetRefusal> refused;
  std::vector<Uuid> roots;
  std::vector<LibraryPlannedInput> inputs;
  Document snapshot;  // the portable document (EditorCore::document_for_save) captured with the plan
  AutomationState state;
};
struct LibraryReceipt final {
  std::optional<LifecycleRefusal> refusal;
  bool committed{}, history_recorded{};
  std::string label;
  AutomationState state;
};
}  // namespace vecto::core
