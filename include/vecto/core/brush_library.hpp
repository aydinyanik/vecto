#pragma once
#include "vecto/core/appearance.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/action_result.hpp"

namespace vecto::core {
class Editor;
[[nodiscard]] ActionResult capture_brush_artwork(const EditorServices& editor, std::vector<BrushArtShape>& output);
struct BrushPreset final {
  Uuid id{make_uuid_v7()};
  std::string name;
  AppearanceEntry stroke;
  bool builtin{};
  // Named after the tool the brush imitates (Pencil, Watercolor, ...).
  std::string category{"Custom"};
};
[[nodiscard]] std::vector<BrushPreset> builtin_brush_presets();
// A built-in tip or grain mask by key ("ink/tips/ink-round"), named for display.
// All masks decode together, in parallel, on the first call (the library panel
// needs every preset's images for its thumbnails); copies share the pixels.
// Unknown keys return an empty image.
[[nodiscard]] const BrushTextureImage& builtin_brush_image(std::string_view key);
// One built-in mask as a picker or catalog lists it. `category` is the medium
// folder of its key ("ink"); a grain is a tiling texture, anything else a tip.
struct BuiltinBrushImage final {
  std::string key;
  std::string name;
  std::string category;
  bool grain{};
};
// Every built-in mask in key order. Reads names only; no mask is decoded.
[[nodiscard]] const std::vector<BuiltinBrushImage>& builtin_brush_images();
class BrushLibrary final {
 public:
  BrushLibrary();
  [[nodiscard]] const std::vector<BrushPreset>& presets() const noexcept { return presets_; }
  [[nodiscard]] const BrushPreset* find(const Uuid& id) const noexcept;
  [[nodiscard]] Uuid save(std::string name, AppearanceEntry stroke, std::optional<Uuid> replace = {});
  [[nodiscard]] bool remove(const Uuid& id);
  [[nodiscard]] std::string encode(bool include_builtin = false) const;
  [[nodiscard]] ActionResult load(std::string_view bytes, bool append = false);
 private:
  std::vector<BrushPreset> presets_;
};
}  // namespace vecto::core
