#pragma once
#include "vecto/application/asset_library.hpp"
#include "vecto/application/setup_interface.hpp"
#include "vecto/core/asset_library_edit.hpp"
#include "vecto/core/document.hpp"

namespace vecto::application {
// Setup preset input (docs/plans/setup-presets.md section 4). Owned inputs replace nested default children at
// their hierarchy position; referenced inputs retarget explicit references that pointed at the default.
enum class SetupInputBinding : std::uint8_t { owned, referenced };
struct SetupInput final {
  core::Uuid id;
  std::string name;
  SetupInputBinding binding{SetupInputBinding::owned};
  bool required{}, collection{};
  std::vector<core::Uuid> defaults;  // Saved-document ids, in hierarchy order.
  std::vector<std::string> accepted_kinds{};  // Empty accepts any node kind; otherwise stable setup_input_kinds tokens.
};
struct SetupInputAssignment final {
  core::Uuid input;
  std::vector<core::Uuid> objects;  // Destination-document ids, in supplied order.
};
// Defensive parser allocation bound, not an authoring/UI input limit.
inline constexpr std::size_t kSetupInputReadLimit = 100000;
[[nodiscard]] std::vector<std::string> setup_input_kinds();
[[nodiscard]] std::string_view setup_input_kind(const core::Document&, const core::Uuid&);
[[nodiscard]] bool setup_input_accepts(const SetupInput&, const core::Document&, const core::Uuid&);
struct NativeAssetInfo final {
  core::Uuid source_document, source_artboard;
  std::vector<core::Uuid> source_roots, roots;
  core::Point origin;  // Source-artboard coordinates; never baked into authored nodes or keys.
  core::Rect preview_bounds;  // World coordinates in the packaged document.
  std::int64_t preview_frame{};
  std::vector<SetupInput> inputs;  // Empty for plain Save Selection assets.
  std::vector<core::Uuid> dependencies;  // Saved roots added because the selection references them.
  SetupInterface controls;  // Widgets targeting saved-document ids; placed on the preset group.
};
struct NativeAsset final { core::Document document; NativeAssetInfo info; };
struct PreparedLibraryAsset final {
  LibraryAsset asset;
  std::shared_ptr<const core::AssetLibraryEdit> edit;
};
[[nodiscard]] NativeAsset capture_native_asset(const core::Document&, const std::vector<core::Uuid>&,
    core::Point origin, core::Rect preview_bounds, std::int64_t frame, std::vector<SetupInput> inputs = {},
    SetupInterface controls = {});
// Input defaults and interface targets name source-document ids on capture and saved-document ids afterwards; throws std::invalid_argument.
void validate_setup_inputs(const core::Document&, const NativeAssetInfo&);
// Roots outside the selection that it references (fields, sources, targets), closed over their own
// references; they are saved as separate roots. Throws std::invalid_argument.
[[nodiscard]] std::vector<core::Uuid> native_asset_dependencies(const core::Document&, const std::vector<core::Uuid>& selection);
// True when every saved root besides dependencies is an owned input default: applying copies the
// defaults' FX and children onto each supplied object instead of placing new content.
[[nodiscard]] bool setup_attachment_preset(const NativeAssetInfo&);
void write_native_asset_info(const std::filesystem::path&, const NativeAssetInfo&);
[[nodiscard]] NativeAssetInfo read_native_asset_info(const std::filesystem::path& directory);
[[nodiscard]] NativeAsset read_native_asset(const std::filesystem::path&);
// Collection/rendering adapters operate on a private snapshot and staging folder.
// They return a PNG preview and must leave every source resource owned by the folder.
using NativeAssetPrepare = std::function<std::vector<std::uint8_t>(NativeAsset&,
    const std::filesystem::path&, std::stop_token)>;
}  // namespace vecto::application
