#include "preview_worker.hpp"
#include "vecto/core/compact_image_pixels.hpp"
#include "vecto/core/color.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_codec.hpp"
#include "vecto/core/resource_budget.hpp"
#include <cstring>
#include <stdexcept>
#include <type_traits>
#include <unordered_map>

namespace vecto::application {
namespace {
constexpr std::uint32_t kRequestMagic = 0x31525056;  // "VPR1"
constexpr std::uint32_t kResultMagic = 0x31535056;   // "VPS1"
constexpr std::size_t kDocumentLimit = 256ULL * 1024 * 1024;
constexpr std::size_t kImageBytesLimit = 512ULL * 1024 * 1024;
constexpr std::size_t kFontBytesLimit = 128ULL * 1024 * 1024;
constexpr std::size_t kTextLimit = 64U * 1024;
constexpr std::size_t kCountLimit = 4096;
constexpr std::size_t kTargetLimit = 128;

struct Writer final {
  const PreviewSink& sink;
  void bytes(const void* data, std::size_t size) {
    if (size) sink({static_cast<const std::uint8_t*>(data), size});
  }
  template <class T> void pod(const T& value) {
    static_assert(std::is_trivially_copyable_v<T>);
    bytes(&value, sizeof(T));
  }
  void text(std::string_view value) { pod<std::uint64_t>(value.size()); bytes(value.data(), value.size()); }
};

struct Reader final {
  const PreviewSource& source;
  std::size_t image_bytes{}, font_bytes{};
  void bytes(void* data, std::size_t size) {
    if (size) source({static_cast<std::uint8_t*>(data), size});
  }
  template <class T> T pod() {
    static_assert(std::is_trivially_copyable_v<T>);
    T value;
    bytes(&value, sizeof(T));
    return value;
  }
  // Validates the declared extent before allocating it.
  std::size_t length(std::size_t limit) {
    const auto size = pod<std::uint64_t>();
    if (size > limit) throw std::runtime_error("Preview transfer field exceeds its limit");
    return static_cast<std::size_t>(size);
  }
  std::string text(std::size_t limit = kTextLimit) {
    std::string value(length(limit), '\0');
    bytes(value.data(), value.size());
    return value;
  }
};

bool transferable_preset(const RasterExportPreset& preset) {
  RasterExportPreset expected;
  expected.scale = preset.scale;
  expected.png_compression_level = preset.png_compression_level;
  expected.bit_depth = preset.bit_depth;
  return preset == core::canonical_output_preset(expected);
}

void write_image(Writer& out, const core::ImagePixels& image, int depth) {
  const auto* compact = core::compact_pixels(image);
  if (image.external && !compact) throw std::runtime_error("External image surfaces cannot cross the preview worker boundary");
  out.pod(image.width); out.pod(image.height); out.pod(image.source_width); out.pod(image.source_height);
  out.pod(image.orientation); out.pod(image.data_x); out.pod(image.data_y); out.pod(image.full_x);
  out.pod(image.full_y); out.pod(image.full_width); out.pod(image.full_height);
  if (compact) {  // Crosses as the half RGBA it reads as, a chunk at a time.
    out.pod<std::uint64_t>(compact->pixel_count());
    std::vector<core::HalfPixel> chunk(std::min<std::size_t>(compact->pixel_count(), 65536));
    for (std::size_t first = 0; first < compact->pixel_count(); first += chunk.size()) {
      const auto count = std::min(chunk.size(), compact->pixel_count() - first);
      compact->expand(first, count, chunk.data());
      out.bytes(chunk.data(), count * sizeof(core::HalfPixel));
    }
  } else {
    out.pod<std::uint64_t>(image.half_rgba.size());
    out.bytes(image.half_rgba.data(), image.half_rgba.size() * sizeof(core::HalfPixel));
  }
  out.text(image.status); out.text(image.interpretation);
  out.pod(image.frame_begin); out.pod(image.frame_end);
  out.pod<std::uint8_t>(image.source_frame ? 1 : 0);
  if (image.source_frame) out.pod(*image.source_frame);
  out.pod(image.pixel_aspect_num); out.pod(image.pixel_aspect_den);
  const bool preview = image.preview && depth == 0;
  out.pod<std::uint8_t>(preview ? 1 : 0);
  if (preview) write_image(out, *image.preview, 1);
}

std::shared_ptr<const core::ImagePixels> read_image(Reader& in, int depth) {
  auto image = std::make_shared<core::ImagePixels>();
  image->width = in.pod<std::uint32_t>(); image->height = in.pod<std::uint32_t>();
  image->source_width = in.pod<std::uint32_t>(); image->source_height = in.pod<std::uint32_t>();
  image->orientation = in.pod<int>(); image->data_x = in.pod<int>(); image->data_y = in.pod<int>();
  image->full_x = in.pod<int>(); image->full_y = in.pod<int>();
  image->full_width = in.pod<int>(); image->full_height = in.pod<int>();
  const auto count = in.length(16384ULL * 16384);
  if (count != std::uint64_t(image->width) * image->height || image->width > 16384 || image->height > 16384)
    throw std::runtime_error("Preview transfer image extent is inconsistent");
  if (count * sizeof(core::HalfPixel) > kImageBytesLimit - in.image_bytes)
    throw core::ResourceLimit("preview transfer images");
  in.image_bytes += count * sizeof(core::HalfPixel);
  image->half_rgba.resize(count);
  in.bytes(image->half_rgba.data(), count * sizeof(core::HalfPixel));
  image->status = in.text(); image->interpretation = in.text();
  image->frame_begin = in.pod<double>(); image->frame_end = in.pod<double>();
  if (in.pod<std::uint8_t>()) image->source_frame = in.pod<core::SourceFrameId>();
  image->pixel_aspect_num = in.pod<int>(); image->pixel_aspect_den = in.pod<int>();
  if (in.pod<std::uint8_t>()) {
    if (depth) throw std::runtime_error("Preview transfer image previews nest only once");
    image->preview = read_image(in, 1);
  }
  return image;
}

void write_value(Writer& out, const core::AnimationValue& value) {
  out.pod<std::uint8_t>(static_cast<std::uint8_t>(value.index()));
  if (const auto* number = std::get_if<double>(&value)) out.pod(*number);
  else if (const auto* integer = std::get_if<std::int64_t>(&value)) out.pod(*integer);
  else if (const auto* flag = std::get_if<bool>(&value)) out.pod<std::uint8_t>(*flag ? 1 : 0);
  else if (const auto* string = std::get_if<std::string>(&value)) out.text(*string);
  else out.text(core::color_serialized(std::get<core::Color>(value)));
}

core::AnimationValue read_value(Reader& in) {
  switch (in.pod<std::uint8_t>()) {
    case 0: return in.pod<double>();
    case 1: return in.pod<std::int64_t>();
    case 2: return in.pod<std::uint8_t>() != 0;
    case 3: return in.text();
    case 4: {
      const auto color = core::parse_color_serialized(in.text());
      if (!color) throw std::runtime_error("Preview worker returned an invalid color");
      return *color;
    }
    default: throw std::runtime_error("Preview worker returned an unknown value type");
  }
}
} // namespace

void validate_preview_transfer(const OutputSnapshot& capture) {
  if (capture.simulation_replay || capture.playback_frames || !transferable_preset(capture.preset))
    throw std::runtime_error("Isolated previews accept only a still PNG capture");
  for (const auto& image : capture.document.raster.images())
    if (image.video || image.streamed)
      throw std::runtime_error("Previews of video, audio or streamed sources are not yet supported by the isolated preview worker; export a still instead");
  for (const auto& [key, pixels] : capture.images)
    if ((pixels->external && !core::compact_pixels(*pixels)) || (pixels->preview && pixels->preview->external))
      throw std::runtime_error("External image surfaces cannot cross the preview worker boundary");
}

void write_preview_request(const PreviewSink& sink, const OutputSnapshot& capture, std::span<const PreviewTarget> targets) {
  validate_preview_transfer(capture);
  if (targets.size() > kTargetLimit) throw core::ResourceLimit("preview targets");
  const auto document = core::DocumentCodec::encode(capture.document);
  if (document.size() > kDocumentLimit) throw core::ResourceLimit("preview document intent");
  Writer out{sink};
  out.pod(kRequestMagic);
  out.text(capture.artboard.text());
  out.pod(capture.source_revision); out.pod(capture.frame);
  out.pod(capture.preset.scale); out.pod(capture.preset.png_compression_level); out.pod(capture.preset.bit_depth);
  out.pod(capture.size.width); out.pod(capture.size.height); out.pod(capture.size.scale);
  out.text(capture.render_setting.text()); out.text(capture.render_setting_name);
  out.pod(capture.transparency_background);
  out.text(document);
  out.pod<std::uint64_t>(capture.images.size());
  for (const auto& [key, pixels] : capture.images) { out.text(key); write_image(out, *pixels, 0); }
  // Shared font blobs cross once; each owner names its blobs by index.
  std::vector<const core::TextFontResource*> blobs;
  std::unordered_map<const core::TextFontResource*, std::uint32_t> index;
  for (const auto& [owner, fonts] : capture.fonts)
    for (const auto& blob : fonts.blobs)
      if (index.emplace(blob.get(), static_cast<std::uint32_t>(blobs.size())).second) blobs.push_back(blob.get());
  out.pod<std::uint64_t>(blobs.size());
  for (const auto* blob : blobs) {
    out.pod(blob->fingerprint);
    out.pod<std::uint64_t>(blob->bytes.size()); out.bytes(blob->bytes.data(), blob->bytes.size());
  }
  out.pod<std::uint64_t>(capture.fonts.size());
  for (const auto& [owner, fonts] : capture.fonts) {
    out.text(owner);
    out.pod<std::uint64_t>(fonts.blobs.size());
    for (const auto& blob : fonts.blobs) out.pod(index.at(blob.get()));
    out.pod<std::uint64_t>(fonts.family_aliases.size());
    for (const auto& alias : fonts.family_aliases) { out.text(alias.requested); out.text(alias.resolved); }
  }
  out.pod<std::uint64_t>(targets.size());
  for (const auto& target : targets) { out.text(target.owner.text()); out.text(target.property); }
}

PreviewRequest read_preview_request(const PreviewSource& source) {
  Reader in{source};
  if (in.pod<std::uint32_t>() != kRequestMagic) throw std::runtime_error("Preview worker request has an unknown version");
  PreviewRequest request;
  auto& capture = request.capture;
  capture.artboard = core::Uuid(in.text());
  capture.source_revision = in.pod<std::uint64_t>(); capture.frame = in.pod<std::int64_t>();
  RasterExportPreset preset;
  preset.scale = in.pod<double>(); preset.png_compression_level = in.pod<std::uint32_t>();
  preset.bit_depth = in.pod<std::uint32_t>();
  capture.preset = core::canonical_output_preset(preset);
  OutputSize size;
  size.width = in.pod<std::uint32_t>(); size.height = in.pod<std::uint32_t>(); size.scale = in.pod<double>();
  capture.render_setting = core::Uuid(in.text()); capture.render_setting_name = in.text();
  capture.transparency_background = in.pod<core::TransparencyBackground>();
  const auto document = in.text(kDocumentLimit);
  if (const auto decoded = core::DocumentCodec::decode(document, capture.document); !decoded.ok)
    throw std::runtime_error("Preview worker could not decode the captured document: " + decoded.message);
  const auto* board = capture.document.find_artboard(capture.artboard);
  if (!board) throw std::runtime_error("Preview worker capture lacks its artboard");
  capture.size = resolve_output_size(capture.document, *board, capture.preset);
  if (capture.size.width != size.width || capture.size.height != size.height || capture.size.scale != size.scale)
    throw std::runtime_error("Preview worker resolved different output dimensions");
  const auto images = in.length(kCountLimit);
  for (std::size_t i = 0; i < images; ++i) {
    auto key = in.text();
    capture.images.emplace(std::move(key), read_image(in, 0));
  }
  std::vector<std::shared_ptr<const core::TextFontResource>> blobs(in.length(kCountLimit));
  for (auto& blob : blobs) {
    auto resource = std::make_shared<core::TextFontResource>();
    resource->fingerprint = in.pod<std::uint64_t>();
    const auto bytes = in.length(kFontBytesLimit - in.font_bytes);
    in.font_bytes += bytes;
    resource->bytes.resize(bytes);
    in.bytes(resource->bytes.data(), bytes);
    blob = std::move(resource);
  }
  const auto owners = in.length(kCountLimit);
  for (std::size_t i = 0; i < owners; ++i) {
    auto owner = in.text();
    core::TextFontResources fonts;
    fonts.blobs.resize(in.length(blobs.size()));
    for (auto& blob : fonts.blobs) {
      const auto at = in.pod<std::uint32_t>();
      if (at >= blobs.size()) throw std::runtime_error("Preview transfer font index is out of range");
      blob = blobs[at];
    }
    fonts.family_aliases.resize(in.length(kCountLimit));
    for (auto& alias : fonts.family_aliases) { alias.requested = in.text(); alias.resolved = in.text(); }
    capture.fonts.emplace(std::move(owner), std::move(fonts));
  }
  request.targets.resize(in.length(kTargetLimit));
  for (auto& target : request.targets) { target.owner = core::Uuid(in.text()); target.property = in.text(); }
  return request;
}

void write_preview_result(const PreviewSink& sink, const PreviewResult& result) {
  if (result.png.size() > kPreviewPngLimit) throw core::ResourceLimit("preview PNG");
  Writer out{sink};
  out.pod(kResultMagic); out.pod<std::uint8_t>(0);
  out.pod(result.width); out.pod(result.height);
  out.pod<std::uint64_t>(result.png.size()); out.bytes(result.png.data(), result.png.size());
  out.pod<std::uint64_t>(result.values.size());
  for (const auto& value : result.values) {
    out.text(value.owner.text()); out.text(value.property);
    out.pod<std::uint8_t>(value.value ? 1 : 0);
    if (value.value) write_value(out, *value.value);
  }
}

void write_preview_failure(const PreviewSink& sink, bool limit, std::string_view message) {
  Writer out{sink};
  out.pod(kResultMagic); out.pod<std::uint8_t>(limit ? 2 : 1);
  out.text(message.substr(0, kTextLimit));
}

PreviewResult read_preview_result(const PreviewSource& source, std::span<const PreviewTarget> targets) {
  Reader in{source};
  if (in.pod<std::uint32_t>() != kResultMagic) throw std::runtime_error("Preview worker result has an unknown version");
  const auto status = in.pod<std::uint8_t>();
  if (status == 2) {
    auto stage = in.text();
    if (constexpr std::string_view prefix = "Output memory budget exceeded: "; stage.starts_with(prefix))
      stage.erase(0, prefix.size());
    throw core::ResourceLimit(stage);
  }
  if (status != 0) throw std::runtime_error(in.text());
  PreviewResult result;
  result.width = in.pod<std::uint32_t>(); result.height = in.pod<std::uint32_t>();
  result.png.resize(in.length(kPreviewPngLimit));
  in.bytes(result.png.data(), result.png.size());
  // Values answer the requested targets in order; never intern worker-supplied ids.
  if (in.length(kTargetLimit) != targets.size()) throw std::runtime_error("Preview worker returned other targets");
  result.values.resize(targets.size());
  for (std::size_t i = 0; i < targets.size(); ++i) {
    auto& value = result.values[i];
    if (in.text() != targets[i].owner.text() || in.text() != targets[i].property)
      throw std::runtime_error("Preview worker returned other targets");
    value.owner = targets[i].owner; value.property = targets[i].property;
    if (in.pod<std::uint8_t>()) value.value = read_value(in);
  }
  return result;
}
} // namespace vecto::application
