#pragma once
#include "vecto/core/document.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/video_intent.hpp"
#include "vecto/core/artboard_composition.hpp"
#include <stop_token>

namespace vecto::core {
struct EditorialImport;
struct EditorialComposition final {
  std::string name;
  std::shared_ptr<EditorialImport> source;
  ArtboardCompositionIntent timing;
  bool enabled{true};
};
struct EditorialTrack final {
  std::string name;
  EditorialContainer intent;
  std::vector<ImageIntent> clips;
  bool enabled{true};
  std::vector<EditorialComposition> compositions;
};
struct EditorialImport final {
  std::string name;
  EditorialContainer intent;
  double width{1920}, height{1080};
  // OTIO order: bottom to top. Hierarchy children use the opposite order.
  std::vector<EditorialTrack> tracks;
  std::vector<std::string> report;
};
// Prepared on a worker against an immutable document snapshot. Only publication
// and one ordinary history entry happen on the editor thread.
struct PreparedEditorialImport final {
  Document document;
  Uuid artboard, first_clip, base_artboard;
  std::uint64_t base_revision{};
};
[[nodiscard]] PreparedEditorialImport prepare_editorial_import(
    const Document&, const Uuid& active_artboard, const EditorialImport&, std::stop_token = {});
enum class ClipEdit { move, trim_in, trim_out };
struct ClipTimingEdit final { Uuid id; VideoIntent timing; };
} // namespace vecto::core
