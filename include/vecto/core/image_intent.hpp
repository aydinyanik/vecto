#pragma once
#include "vecto/core/audio_fx.hpp"
#include "vecto/core/document_primitives.hpp"
#include "vecto/core/half_float.hpp"
#include "vecto/core/image_source_target.hpp"
#include "vecto/core/video_intent.hpp"
#include "vecto/core/gltf_intent.hpp"
#include "vecto/core/gaussian_splat_intent.hpp"
#include "vecto/core/source_frame.hpp"
#include "vecto/core/recording_input.hpp"
#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <functional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace vecto::core {
struct SoundAudioData;
struct GltfSource;
struct GaussianSplatSource;
enum class ImageInputSpace { automatic, srgb, linear_srgb };
// How the source's alpha relates to its RGB (image_io::InputAlpha). Automatic follows
// the file, as Photoshop and After Effects do; Ignore keeps all RGB and drops alpha.
enum class ImageAlpha { automatic, straight, premultiplied, ignore };  // image_io::InputAlpha order.
// Source material is retained by history, never encoded into ordinary JSON. A multi-pass EXR
// over image_limits::resident_source_bytes stays on disk: `bytes` is empty, the file's size and
// modification time name the revision read, and every decode reads the file again and checks
// it against the image's digest.
struct ImageOriginal final {
  std::vector<std::uint8_t> bytes;
  std::uint64_t file_size{};
  std::int64_t file_time{};
  [[nodiscard]] bool on_disk() const noexcept { return bytes.empty() && file_size; }
};
struct ImageIntent final : VectoObjectIntent {
  ImageIntent() : VectoObjectIntent("Image") {}
  Uuid asset;
  std::string locator;
  std::string digest;
  bool relative_path{true};
  bool embedded{}; // Original bytes are an immutable project resource; locator is provenance.
  // Stored image within the source: 0 is the whole file (a PSD's composite),
  // n is PSD layer record n. A source reference, not an animated property.
  std::uint32_t layer{};
  // Render pass (AOV) within a multichannel EXR (image_io::ExrPass::name); empty is
  // the flat image. A source reference like `layer`, not an animated property.
  std::string pass;
  ImageInputSpace input_space{ImageInputSpace::automatic};
  ImageAlpha alpha{ImageAlpha::automatic};  // A stored source setting like input_space; not animated.
  std::string interpretation;
  double width{100}, height{100};
  // Stream from Disk (scanned drawings, Stage 12a): the linked file is decoded on
  // demand into a bounded shared cache instead of being retained and decoded at
  // open. A stored source setting like input_space; not animated.
  bool streamed{};
  // A Material's texture file (shader-graph.md 5.5): owned by the Materials that read it, not a
  // scene object. It is left out of the Object Manager, stays in References while linked, and
  // is removed with the last Material use (remove_unused_texture_images).
  bool material_texture{};
  // Data Source images (data-sources.md 6.4): how a file named by a cell sits in this frame, and
  // the Fields list that picks it per clone (optional when read, empty on every older file).
  ImageFit fit{ImageFit::fit};
  std::vector<FieldAssignment> field_assignments;
  // The resolved file a link or Field layer chose, on disposable evaluation copies only: never
  // authored and never serialized. Empty shows the authored image.
  std::string data_file;
  std::shared_ptr<const ImageOriginal> original;
  std::optional<VideoIntent> video;
  std::optional<GltfReferenceIntent> gltf;
  std::shared_ptr<const GltfSource> gltf_source; // Immutable accepted revision; not serialized.
  // Gaussian Splat reference (gaussian-splats.md): the link is this image's source.
  std::optional<GaussianSplatIntent> splat;
  std::shared_ptr<const GaussianSplatSource> splat_source; // Decoded revision; not serialized.
  std::vector<AudioCurveProbe> audio_probes;
  // Like original, this shared runtime resource is excluded from document JSON
  // and equality; decoded frames are never baked into authored image state.
  std::shared_ptr<VideoFrameSource> video_source;
  std::shared_ptr<const RecordingInputSource> recording_source;
  std::shared_ptr<const SoundAudioData> audio_source;
  // Disposable video-sound preparation state, never serialized or compared.
  bool audio_pending{};
  std::string audio_error;
  friend bool operator==(const ImageIntent& a, const ImageIntent& b) {
    return static_cast<const VectoObjectIntent&>(a) == static_cast<const VectoObjectIntent&>(b) &&
        a.asset == b.asset && a.locator == b.locator && a.digest == b.digest && a.relative_path == b.relative_path && a.embedded == b.embedded &&
        a.layer == b.layer && a.pass == b.pass && a.streamed == b.streamed && a.material_texture == b.material_texture &&
        a.input_space == b.input_space && a.alpha == b.alpha && a.interpretation == b.interpretation &&
        a.width == b.width && a.height == b.height && a.video == b.video && a.gltf == b.gltf && a.splat == b.splat && a.audio_probes == b.audio_probes &&
        a.fit == b.fit && a.field_assignments == b.field_assignments && a.data_file == b.data_file;
  }
};
inline bool is_editorial_audio(const ImageIntent& image) noexcept {
  return image.video && image.video->editorial && image.video->editorial->audio;
}
inline bool has_audio_stream(const ImageIntent& image) noexcept {
  return is_editorial_audio(image) || (image.video && image.video->has_audio);
}
struct ImagePixels;
// Disposable adapter-owned storage (GPU images or host video planes). Native
// handles stay outside the core; CPU-only consumers explicitly request a
// software-decoded representation.
class ExternalImage {
 public:
  virtual ~ExternalImage() = default;
  virtual std::size_t byte_size() const noexcept = 0;
  virtual std::shared_ptr<const ImagePixels> cpu_pixels() const = 0;
  // Whether byte_size() is device memory (charged to the GPU cache budget) or RAM.
  virtual bool device_memory() const noexcept { return true; }
};
// One premultiplied linear-sRGB pixel as IEEE half floats, unclamped: HDR and
// wide-gamut sources keep values above one or below zero.
using HalfPixel = std::array<std::uint16_t, 4>;
// Long edge of ImagePixels::preview.
inline constexpr std::uint32_t kImagePreviewEdge = 1024;
// Disposable immutable oriented pixels; independent of codecs and renderers.
struct ImagePixels final {
  std::uint32_t width{}, height{};
  // Original file windows precede orientation; rgba uses oriented pixel centers
  // (x + .5, y + .5), mapped across the object's centered width/height rectangle.
  std::uint32_t source_width{}, source_height{};
  int orientation{1};
  int data_x{}, data_y{}, full_x{}, full_y{}, full_width{}, full_height{};
  std::vector<HalfPixel> half_rgba;
  // Box-filtered copy whose long edge is at most kImagePreviewEdge, for large
  // stills only. Live views use it at adequate density and during full uploads.
  std::shared_ptr<const ImagePixels> preview;
  std::shared_ptr<const ExternalImage> external;
  std::string status;
  std::string interpretation;
  // Pixels the decoder found with a NaN or Inf sample (stored as NaN in every channel);
  // NaN Cleanup repairs them and passes clean frames through untouched.
  std::uint64_t nonfinite_pixels{};
  // Decoded video sample's half-open source PTS interval in seconds; unknown
  // (end <= begin) for stills and sources that cannot report timestamps.
  double frame_begin{}, frame_end{};
  std::optional<SourceFrameId> source_frame;
  int pixel_aspect_num{1}, pixel_aspect_den{1};
};
inline std::size_t image_pixel_bytes(const ImagePixels& pixels) noexcept {
  return pixels.half_rgba.size() * sizeof(HalfPixel) + (pixels.preview ? image_pixel_bytes(*pixels.preview) : 0) +
      (pixels.external ? pixels.external->byte_size() : 0);
}
[[nodiscard]] inline std::array<float, 4> half_to_float_pixel(const HalfPixel& pixel) noexcept {
  return {half_to_float(pixel[0]), half_to_float(pixel[1]), half_to_float(pixel[2]), half_to_float(pixel[3])};
}
[[nodiscard]] inline HalfPixel float_to_half_pixel(const std::array<float, 4>& pixel) noexcept {
  return {float_to_half(pixel[0]), float_to_half(pixel[1]), float_to_half(pixel[2]), float_to_half(pixel[3])};
}
[[nodiscard]] inline std::array<float, 4> image_pixel(const ImagePixels& pixels, std::size_t index) noexcept {
  return half_to_float_pixel(pixels.half_rgba[index]);
}
[[nodiscard]] std::vector<HalfPixel> half_pixels(std::span<const std::array<float, 4>>);
[[nodiscard]] std::vector<std::array<float, 4>> float_pixels(const ImagePixels&);
// Builds `preview` for a still whose long edge exceeds kImagePreviewEdge.
void attach_image_preview(ImagePixels&);
using ImagePixelResolver = std::function<std::shared_ptr<const ImagePixels>(const ImageIntent&)>;
[[nodiscard]] bool valid_image(const ImageIntent&) noexcept;
// A stored render-pass name: 1-255 bytes without control characters.
[[nodiscard]] bool valid_image_pass_name(std::string_view) noexcept;
// The decode settings that change a source's pixels; automatic alpha adds nothing, so
// keys of images without an alpha choice stay as they were.
[[nodiscard]] inline std::string image_decode_settings(const ImageIntent& image) {
  return std::to_string(static_cast<int>(image.input_space)) +
      (image.alpha == ImageAlpha::automatic ? std::string() : "a" + std::to_string(static_cast<int>(image.alpha)));
}
// The authored source's pixels.
[[nodiscard]] inline std::string image_source_key(const ImageIntent& image) {
  return image.digest + ":" + image_decode_settings(image) +
      (image.layer ? "#" + std::to_string(image.layer) : std::string()) +
      (image.pass.empty() ? std::string() : "@" + image.pass);
}
// The pixels an evaluated image shows: a file chosen by a Data Source, or the authored source.
[[nodiscard]] inline std::string image_content_key(const ImageIntent& image) {
  return image.data_file.empty() ? image_source_key(image) : "data-file:" + image.data_file;
}
} // namespace vecto::core
