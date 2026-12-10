#pragma once
#include "vecto/core/content_fingerprint.hpp"
#include "vecto/core/document_value_types.hpp"
#include "vecto/core/fx_baker.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

// Stored FX Baker frames (docs/features/fx-baker.md): derived cache data, never
// document state. A frame is valid while its fingerprint equals the fingerprint of
// the Baker's upstream inputs at that frame; anything else is computed live.
namespace vecto::core {
class Document;

// One Baker on one owner: a shared Style definition bakes each owner separately.
struct FxBakeAddress final {
  Uuid document, owner, baker;
  friend bool operator==(const FxBakeAddress&, const FxBakeAddress&) = default;
  friend auto operator<=>(const FxBakeAddress& a, const FxBakeAddress& b) noexcept {
    if (const auto c = a.document.text() <=> b.document.text(); c != 0) return c;
    if (const auto c = a.owner.text() <=> b.owner.text(); c != 0) return c;
    return a.baker.text() <=> b.baker.text();
  }
};

// A stored frame's raster: premultiplied RGBA F16 in the renderer's linear working
// space, covering `bounds` (owner-local units) at `scale` pixels per unit.
struct FxBakedFrame final {
  std::uint32_t width{}, height{}, row_bytes{};
  std::vector<std::byte> bytes;
  Rect bounds;
  double scale{1};
};

struct FxBakeFrameInfo final {
  ContentFingerprint fingerprint;
  FxBakerFormat format{FxBakerFormat::lossless};
  Rect bounds;
  double scale{1};
  std::uint32_t width{}, height{};
  std::uint64_t disk_bytes{};
};

// What evaluation hands the renderer: the frame to draw at the Baker's position.
// Pixels stay in the store, so retained playback scenes never hold them.
struct FxBakeHandle final {
  FxBakeAddress address;
  std::int64_t frame{};
  ContentFingerprint fingerprint;
  Rect bounds;
  double scale{1};
  friend bool operator==(const FxBakeHandle&, const FxBakeHandle&) = default;
};

// Compact (OpenEXR half RGBA, DWAA) codec, registered by the application: the model
// layer does not link the image codecs. Unregistered: Compact frames neither write nor load.
struct FxBakeCompactCodec final {
  std::vector<std::byte> (*encode)(std::span<const std::byte> half_rgba, std::uint32_t width, std::uint32_t height){};
  bool (*decode)(std::span<const std::byte> encoded, std::uint32_t width, std::uint32_t height,
                 std::span<std::byte> half_rgba){};
};

enum class FxBakeWriteResult : std::uint8_t { written, quota_full, no_location, failed };

// Process-wide store: a saved document's "<name> Bakes" folder beside its file, else
// the playback disk-cache locations ("vecto-fx-bake-v1/<document>").
// Thread-safe. Disk reads and writes block the caller: evaluation only reads the
// in-memory index; pixel loads come from the renderer and the background producer.
class FxBakeStore final {
 public:
  static FxBakeStore& instance();
  FxBakeStore(const FxBakeStore&) = delete;
  FxBakeStore& operator=(const FxBakeStore&) = delete;
  // The stored frame when its fingerprint matches; scans the Baker's files once.
  [[nodiscard]] std::optional<FxBakeHandle> find(const FxBakeAddress&, std::int64_t frame,
                                                 const ContentFingerprint&);
  // Pixels of a found frame (RAM, else disk), and reads the following frames ahead
  // in the background. Null when the file is gone or corrupt.
  [[nodiscard]] std::shared_ptr<const FxBakedFrame> load(const FxBakeHandle&);
  // Atomic publish (temporary file, then rename). Never evicts other frames.
  [[nodiscard]] FxBakeWriteResult write(const FxBakeAddress&, std::int64_t frame, const ContentFingerprint&,
                                        FxBakerFormat, const FxBakedFrame&);
  // Removes only this Baker's files (not undoable). New lookups miss at once; pixels
  // already resident stay loadable for scenes evaluated before, until evicted.
  void clear(const FxBakeAddress&);
  [[nodiscard]] std::map<std::int64_t, FxBakeFrameInfo> frames(const FxBakeAddress&);
  // The folder of this Baker's frames on its owner: where they are stored, else where
  // the next one is written (it may not exist yet). `whole_document` gives the folder of
  // every Baker of the document. Nullopt without a cache location. UTF-8.
  [[nodiscard]] std::optional<std::string> folder(const FxBakeAddress&, bool whole_document = false);
  // Every folder of `document`'s bakes, the written one first (the project's once saved, else
  // the cache's), then folders of earlier saves and the other cache locations. Other derived
  // files kept there (3D particle disk caches) move into the project on its first save. UTF-8.
  [[nodiscard]] std::vector<std::string> document_folders(const Uuid& document);
  // Bytes of all stored bake files under the configured locations.
  [[nodiscard]] std::uint64_t disk_usage();
  // Advances on every write and clear, for status displays.
  [[nodiscard]] std::uint64_t generation() const noexcept;
  static void set_compact_codec(FxBakeCompactCodec);
  // The document is saved at `file` (UTF-8): its Bakers write to "<name> Bakes" beside
  // it, frames stored earlier in the cache move in, and folders of earlier saves stay
  // readable. Unsaved documents bake into the cache locations.
  void set_document_path(const Uuid& document, const std::string& file);
  // Tests: an explicit root instead of the playback disk locations.
  void set_root_for_testing(std::optional<std::string> root);

 private:
  FxBakeStore();
  ~FxBakeStore();
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

// The upstream fingerprint of `baker` on `owner` at `frame`: everything that feeds
// the stack above the Baker (the owner, its hierarchy, objects it references, the
// upstream FX, their sampled animation at that frame, working color space), and
// nothing below it or elsewhere in the document. Nullopt when the Baker is not a
// root-level entry of the owner's stack.
[[nodiscard]] std::optional<ContentFingerprint> fx_bake_fingerprint(
    const Document&, const Uuid& owner, const Uuid& baker, std::int64_t frame);

// Explicit fingerprints for evaluations of a modified document copy (Output
// snapshots): while a scope is active on a thread, evaluation uses only these.
struct FxBakeFingerprintTable final {
  std::map<std::pair<std::string, std::int64_t>, ContentFingerprint> frames;  // (owner+baker, frame)
  [[nodiscard]] static std::string key(const Uuid& owner, const Uuid& baker) { return owner.text() + baker.text(); }
};
class FxBakeFingerprintScope final {
 public:
  explicit FxBakeFingerprintScope(std::shared_ptr<const FxBakeFingerprintTable> table) noexcept;
  ~FxBakeFingerprintScope();
  FxBakeFingerprintScope(const FxBakeFingerprintScope&) = delete;
  FxBakeFingerprintScope& operator=(const FxBakeFingerprintScope&) = delete;
  // The active table, or null for the ordinary document-derived fingerprint.
  [[nodiscard]] static const FxBakeFingerprintTable* active() noexcept;
  // True while any scope is active, even with an empty table (no bakes used).
  [[nodiscard]] static bool scoped() noexcept;
 private:
  std::shared_ptr<const FxBakeFingerprintTable> table_;
  const FxBakeFingerprintTable* previous_table_;
  bool previous_scoped_;
};
} // namespace vecto::core
