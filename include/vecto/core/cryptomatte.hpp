#pragma once
// Cryptomatte, the open ID-matte standard of CG renderers: each pixel of a layer such as
// CryptoObject or CryptoMaterial stores ranks of (id, coverage) pairs, and a manifest names
// each id. A Mask with the Cryptomatte interpretation sums the coverage of its picked names,
// which keeps the render's antialiasing, motion blur and depth of field on the matte edge.

#include "vecto/core/image_intent.hpp"

#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace vecto::core {

// MurmurHash3 (x86, 32-bit, seed 0), the hash Cryptomatte gives names.
[[nodiscard]] std::uint32_t cryptomatte_murmur3(std::string_view name) noexcept;
// The id (a float32 bit pattern) of a name: its hash, with the exponent kept normal and
// finite ("uint32_to_float32").
[[nodiscard]] std::uint32_t cryptomatte_id(std::string_view name) noexcept;
// `<b68061f2>` names an id that has no manifest entry.
[[nodiscard]] std::string cryptomatte_id_text(std::uint32_t id);
[[nodiscard]] std::optional<std::uint32_t> parse_cryptomatte_id_text(std::string_view text) noexcept;

// The authored matte list as text: names separated by commas, a comma or backslash inside a
// name escaped with a backslash ("Null.Bowl.Bowl, Null.Kiwi.Kiwi").
[[nodiscard]] std::string cryptomatte_matte_text(std::span<const std::string> mattes);
[[nodiscard]] std::vector<std::string> parse_cryptomatte_matte_text(std::string_view text);

// One decoded layer. Rank r of pixel p is ranks[r][p]: its low 16 bits index `ids`, its high
// 16 bits are the coverage in 1/65535 steps. Index 0 is no id, at zero coverage. Ranks that
// hold no coverage anywhere are dropped.
struct CryptomatteData final {
  std::string layer;
  std::uint32_t width{}, height{};
  std::vector<std::uint32_t> ids{0};  // ids[0] is the empty entry; the others ascend.
  std::vector<std::pair<std::string, std::uint32_t>> manifest;  // Name and id, in name order.
  std::vector<std::vector<std::uint32_t>> ranks;
  // The most distinct ids a layer holds; further ids are dropped from the matte.
  static constexpr std::size_t kMaximumIds = 65535;

  [[nodiscard]] std::size_t byte_size() const noexcept;
  // The index of `id` in `ids`, or 0.
  [[nodiscard]] std::uint16_t index_of(std::uint32_t id) const noexcept;
  // The manifest name of `id`, or its id text.
  [[nodiscard]] std::string name_of(std::uint32_t id) const;
  // The id covering most of pixel (x, y), if any.
  [[nodiscard]] std::optional<std::uint32_t> pick(std::uint32_t x, std::uint32_t y) const noexcept;
};

// The ids a matte list names: manifest names, `<hex>` ids, names hashed without a manifest
// entry, and wildcards (* and ?) matched against the manifest names. Ascending, distinct.
[[nodiscard]] std::vector<std::uint32_t> cryptomatte_ids(const CryptomatteData& data,
                                                        std::span<const std::string> mattes);
// Whether `pattern` (with * and ?) matches all of `name`.
[[nodiscard]] bool cryptomatte_wildcard_match(std::string_view pattern, std::string_view name) noexcept;

// Pixels of a layer made on the GPU from its resident ranks and a lookup table: lut[i] is the
// premultiplied color that a full coverage of ids[i] contributes. They stand as an
// ImagePixels' `external`; cpu_pixels() computes the same result on the CPU. The bytes are
// the shared layer's RAM (the renderer budgets its own textures).
class CryptomatteImage final : public ExternalImage {
 public:
  CryptomatteImage(std::shared_ptr<const CryptomatteData> data, std::vector<HalfPixel> lut);
  std::size_t byte_size() const noexcept override;
  bool device_memory() const noexcept override { return false; }
  std::shared_ptr<const ImagePixels> cpu_pixels() const override;
  [[nodiscard]] const std::shared_ptr<const CryptomatteData>& data() const noexcept { return data_; }
  [[nodiscard]] const std::vector<HalfPixel>& lut() const noexcept { return lut_; }

 private:
  std::shared_ptr<const CryptomatteData> data_;
  std::vector<HalfPixel> lut_;
};

// The matte of `ids`: opaque white where they cover the pixel.
[[nodiscard]] std::shared_ptr<const CryptomatteImage> cryptomatte_matte(std::shared_ptr<const CryptomatteData> data,
                                                                      std::span<const std::uint32_t> ids);
// The layer's ID colors for picking: the ids in `ids` at full strength, the others dimmed.
[[nodiscard]] std::shared_ptr<const CryptomatteImage> cryptomatte_display(std::shared_ptr<const CryptomatteData> data,
                                                                        std::span<const std::uint32_t> ids);
// The layer's ID colors (each id in its own color), as a Cryptomatte layer displays.
[[nodiscard]] std::shared_ptr<const CryptomatteImage> cryptomatte_colors(std::shared_ptr<const CryptomatteData> data);
// Pixels with the size and windows of `layout` drawn from `image`.
[[nodiscard]] std::shared_ptr<const ImagePixels> cryptomatte_pixels(const ImagePixels& layout,
                                                                    std::shared_ptr<const CryptomatteImage> image);
[[nodiscard]] const CryptomatteImage* cryptomatte_image(const ImagePixels& pixels) noexcept;

}  // namespace vecto::core
