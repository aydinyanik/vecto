#pragma once
// Render-engine defects: pixels a decoded image or sequence frame holds as NaN or Inf
// (live-effects.md, NaN Cleanup). The log keeps, per image object, what the frames shown
// this session decoded to; a sequence's own report adds the frames scanned or cached.
#include "vecto/core/document_value_types.hpp"
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <stop_token>
#include <utility>
#include <vector>

namespace vecto::core {
class Document;
struct EvaluatedScene;
struct ImageIntent;

struct ImageDefects final {
  Uuid owner;
  // Defective pixels of the frame shown now; 0 when it is clean or not shown.
  std::uint64_t current{};
  // Source frame numbers (file numbers of a sequence; 0 for a still) with defects.
  std::vector<std::pair<std::int64_t, std::uint64_t>> frames;
  // Sequence frames not decoded yet, which Scan Frames checks.
  std::size_t unchecked{};
  // An enabled NaN Cleanup on the object repairs them.
  bool repaired{};
  friend bool operator==(const ImageDefects&, const ImageDefects&) = default;
};

class ImageDefectLog final {
 public:
  // UI thread, after each adopted frame: records the defects of the images it shows.
  // Returns whether anything a warning shows changed.
  bool record(const EvaluatedScene&);
  void clear() noexcept;
  [[nodiscard]] std::uint64_t revision() const noexcept { return revision_; }

 private:
  struct Entry final {
    std::map<std::int64_t, std::uint64_t> frames;
    std::uint64_t current{};
    bool repaired{};
  };
  friend std::vector<ImageDefects> image_defects(const Document&, const ImageDefectLog&);
  std::vector<std::pair<Uuid, Entry>> entries_;  // in the order images first showed defects
  std::uint64_t revision_{};
};

// Every image object of the document with defects seen this session or reported by its
// sequence, in log order.
[[nodiscard]] std::vector<ImageDefects> image_defects(const Document&, const ImageDefectLog&);
[[nodiscard]] std::optional<ImageDefects> image_defects(const Document&, const ImageDefectLog&, const Uuid& owner);

// Scan Frames: decodes every frame of an image sequence not checked yet, so its report lists
// all defective frames. `progress` receives frames done and frames to do. Returns the frames
// decoded; 0 for a still or a fully checked sequence. Throws when a frame cannot be read.
std::size_t scan_image_defects(const ImageIntent&, std::stop_token,
    const std::function<void(std::size_t done, std::size_t total)>& progress = {});
} // namespace vecto::core
