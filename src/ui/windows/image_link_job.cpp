#include "image_link_job.hpp"
#include "vecto/core/references.hpp"
#include "vecto/core/compact_image_pixels.hpp"
#include "gltf_link_job.hpp"
#include "splat_link_job.hpp"
#include "scan_still_source.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/application/render_passes.hpp"
#include "vecto/core/cryptomatte.hpp"
#include "vecto/color/icc.hpp"
#include "vecto/image_io/exr_passes.hpp"
#include "vecto/image_io/image_io.hpp"
#ifdef VECTO_VIDEO_MEDIA
#include "vecto/application/image_sequence.hpp"
#include "vecto/application/video_media.hpp"
#endif
#include <exception>
#include <fstream>
#include <stdexcept>
#include <thread>
#include <utility>
#include <algorithm>

namespace vecto::ui::windows {
namespace {
std::shared_ptr<const core::ImagePixels> pixels_of(image_io::DecodedImage decoded) {
  auto pixels = std::make_shared<core::ImagePixels>();
  pixels->width = decoded.metadata.width; pixels->height = decoded.metadata.height;
  pixels->source_width=decoded.metadata.source_width; pixels->source_height=decoded.metadata.source_height;
  pixels->orientation=decoded.metadata.orientation;
  pixels->data_x=decoded.metadata.data_x; pixels->data_y=decoded.metadata.data_y;
  pixels->full_x=decoded.metadata.full_x; pixels->full_y=decoded.metadata.full_y;
  pixels->full_width=decoded.metadata.full_width; pixels->full_height=decoded.metadata.full_height;
  pixels->status = decoded.metadata.warning;
  pixels->nonfinite_pixels = decoded.nonfinite_pixels;
  pixels->half_rgba = std::move(decoded.half_pixels);
  std::string interpretation;
  switch (decoded.metadata.interpretation) {
    case image_io::Interpretation::assumed_srgb: interpretation = "Assumed sRGB"; break;
    case image_io::Interpretation::tagged_srgb: interpretation = "Tagged sRGB"; break;
    case image_io::Interpretation::assigned_srgb: interpretation = "Assigned sRGB"; break;
    case image_io::Interpretation::assigned_linear_srgb: interpretation = "Assigned linear sRGB"; break;
    case image_io::Interpretation::tagged_adobe_rgb: interpretation = "Tagged Adobe RGB (1998)"; break;
    case image_io::Interpretation::tagged_display_p3: interpretation = "Tagged Display P3"; break;
    // Custom RGB ICC: the persisted label carries the profile's content identity, so a
    // relinked source with another profile is detected even under the same name.
    case image_io::Interpretation::tagged_icc:
      interpretation = "Tagged ICC: " + decoded.metadata.profile_description +
          " (sha256 " + decoded.metadata.profile_sha256.substr(0, 12) + ")";
      break;
    // ICC-005: CMYK ink converted once through its embedded CMYK profile.
    case image_io::Interpretation::tagged_cmyk:
      interpretation = "Tagged CMYK: " + decoded.metadata.profile_description +
          " (sha256 " + decoded.metadata.profile_sha256.substr(0, 12) + ")";
      break;
    default: interpretation = "Unsupported input profile / explicit assignment required"; break;
  }
  pixels->interpretation=std::move(interpretation);
  // A Cryptomatte layer shows its ID colors, drawn on the GPU from its ranks.
  if (decoded.cryptomatte) pixels->external = core::cryptomatte_colors(std::move(decoded.cryptomatte));
  if (decoded.compact_channels)
    pixels->external = std::make_shared<core::CompactImagePixels>(*pixels, decoded.compact_channels,
                                                                  std::move(decoded.compact_half));
  core::attach_image_preview(*pixels);
  return pixels;
}
image_io::InputSpace input_space(const core::ImageIntent& intent) {
  return intent.input_space == core::ImageInputSpace::srgb ? image_io::InputSpace::assign_srgb :
      intent.input_space == core::ImageInputSpace::linear_srgb ? image_io::InputSpace::assign_linear_srgb
                                                                : image_io::InputSpace::automatic;
}
// Each decoded image builds its preview on its own thread.
std::vector<std::shared_ptr<const core::ImagePixels>> pixels_of(std::vector<image_io::DecodedImage> decoded) {
  std::vector<std::shared_ptr<const core::ImagePixels>> pixels(decoded.size());
  std::vector<std::exception_ptr> errors(decoded.size());
  {
    std::vector<std::jthread> threads;
    for (std::size_t n = 0; n < decoded.size(); ++n)
      threads.emplace_back([&, n] {
        try { pixels[n] = pixels_of(std::move(decoded[n])); } catch (...) { errors[n] = std::current_exception(); }
      });
  }
  for (const auto& error : errors) if (error) std::rethrow_exception(error);
  return pixels;
}
std::filesystem::path locator_path(const std::string& locator) {
  return std::filesystem::path(std::u8string(locator.begin(), locator.end()));
}
std::shared_ptr<const core::ImageOriginal> on_disk_original(std::uintmax_t size, std::filesystem::file_time_type modified) {
  auto original = std::make_shared<core::ImageOriginal>();
  original->file_size = size; original->file_time = modified.time_since_epoch().count();
  return original;
}
// A large source stays on disk: decoding reads it where it lies (a render's passes, the rows of
// a TIFF or Photoshop document) instead of holding a copy for the document and its history.
bool keep_on_disk(std::uintmax_t size) { return size > core::image_limits::resident_source_bytes; }
// The SHA-256 of a file read in chunks; `total` receives the bytes read.
std::string file_digest(const std::filesystem::path& path, std::stop_token stop, std::uint64_t& total) {
  std::ifstream file(path, std::ios::binary);
  if (!file) throw std::runtime_error("Missing or unreadable source — use Relink Image to repair");
  color::icc::Sha256 hash;
  std::vector<std::uint8_t> chunk(8U << 20);
  total = 0;
  while (file) {
    if (stop.stop_requested()) throw std::runtime_error("Cancelled");
    file.read(reinterpret_cast<char*>(chunk.data()), static_cast<std::streamsize>(chunk.size()));
    const auto count = static_cast<std::size_t>(file.gcount());
    hash.update({chunk.data(), count});
    total += count;
  }
  return hash.hex();
}
// The digest of a source, streamed from its file when the bytes are not in memory.
std::string source_digest(const core::ImageOriginal& original, const std::filesystem::path& path, std::stop_token stop) {
  if (!original.on_disk()) return color::icc::sha256_hex(original.bytes);
  std::uint64_t total{};
  auto digest = file_digest(path, stop, total);
  if (total != original.file_size) throw std::runtime_error("Image changed during preparation; retry Update Image");
  return digest;
}
// A decode read the file the digest names: it did not change while being read.
void check_unchanged(const core::ImageOriginal& original, const std::filesystem::path& path) {
  if (!original.on_disk()) return;
  std::error_code error;
  const auto size = std::filesystem::file_size(path, error);
  const auto modified = error ? std::filesystem::file_time_type{} : std::filesystem::last_write_time(path, error);
  if (error || size != original.file_size || modified.time_since_epoch().count() != original.file_time)
    throw std::runtime_error("Image changed during preparation; retry Update Image");
}
// Decodes are bounded by the decoded image budget rather than one image's staging.
image_io::Limits decode_limits() {
  image_io::Limits limits;
  limits.working_bytes = std::max(limits.working_bytes, core::image_limits::decoded_budget());
  return limits;
}
std::vector<image_io::DecodedImage> decode_passes(const core::ImageOriginal& original, const std::filesystem::path& path,
    std::span<const image_io::ExrPassRequest> requests, image_io::InputSpace input, std::stop_token stop) {
  auto decoded = original.on_disk()
      ? image_io::decode_exr_passes(path, requests, input, decode_limits(), stop, image_io::PixelStorage::half)
      : image_io::decode_exr_passes(original.bytes, requests, input, decode_limits(), stop, image_io::PixelStorage::half);
  check_unchanged(original, path);
  return decoded;
}
#ifdef VECTO_VIDEO_MEDIA
// Frames decode when shown and a sequence's passes share them; nothing decodes while preparing.
std::shared_ptr<const core::ImagePixels> sequence_pixels(const core::ImageIntent& image) {
  auto pixels = std::make_shared<core::ImagePixels>();
  pixels->width = std::uint32_t(image.width);
  pixels->height = std::uint32_t(image.height);
  return pixels;
}
#endif
}  // namespace
std::vector<ImagePassInfo> image_passes(const core::ImageIntent& image) {
#ifdef VECTO_VIDEO_MEDIA
  const bool sequence = application::is_image_sequence(image);
#else
  constexpr bool sequence = false;
#endif
  if (!image.original && !sequence) return {};
  static const std::vector<std::uint8_t> no_bytes;
  const auto& bytes = sequence ? no_bytes : image.original->bytes;
  if (!sequence && !image.original->on_disk() &&
      (bytes.size() < 4 || bytes[0] != 0x76 || bytes[1] != 0x2f || bytes[2] != 0x31 || bytes[3] != 1)) return {};
  std::vector<ImagePassInfo> result;
  try {
    const auto read = [&] {
#ifdef VECTO_VIDEO_MEDIA
      if (sequence) return application::image_sequence_passes(image);
#endif
      return image.original->on_disk() ? image_io::read_exr_passes(locator_path(image.locator))
                                       : image_io::read_exr_passes(bytes);
    };
    const auto passes = read();
    const auto kinds = application::classify_render_passes(passes);
    for (std::size_t n = 0; n < passes.size(); ++n) {
      const auto& pass = passes[n];
      const bool letters = std::ranges::all_of(pass.channels, [](const auto& channel) { return channel.size() == 1; });
      std::string channels;
      for (const auto& channel : pass.channels) channels += (channels.empty() || letters ? "" : ",") + channel;
      result.push_back({pass.name, std::move(channels), std::string(application::render_pass_kind_name(kinds[n]))});
    }
  } catch (const std::exception&) { return {}; }
  return result;
}
std::vector<ImagePassInfo> document_image_passes(const core::Document& document, const core::ImageIntent& image) {
  if (image.digest.empty()) return {};
  for (const auto& candidate : document.raster.images())
    if (candidate.digest == image.digest && (candidate.original || candidate.video_source)) return image_passes(candidate);
  return {};
}
core::ImageIntent image_sequence_still_at([[maybe_unused]] const core::Document& document, core::ImageIntent image,
                                          [[maybe_unused]] double timeline_seconds) {
#ifdef VECTO_VIDEO_MEDIA
  return application::image_sequence_still(document, std::move(image), timeline_seconds);
#else
  throw std::runtime_error("Image sequences are unavailable in this build");
#endif
}
std::string beauty_pass_name(const std::vector<ImagePassInfo>& passes) {
  if (passes.empty()) return {};
  const auto beauty = std::ranges::find(passes, std::string_view("beauty"), &ImagePassInfo::kind);
  return (beauty != passes.end() ? *beauty : passes.front()).name;
}
void ImageLinkJob::read_source(core::ImageIntent& intent, const std::filesystem::path& path, bool accept_changes,
                               std::stop_token stop, SourceMemo* memo, bool hash) {
  const auto cancelled = [&] { if (stop.stop_requested()) throw std::runtime_error("Cancelled"); };
  auto original = intent.original;
  const bool reread = accept_changes || !original;
  if (reread && memo && memo->files.contains(intent.locator)) {
    original = memo->files.at(intent.locator);
  } else if (reread || original->on_disk()) {
    std::error_code file_error;
    const auto modified = std::filesystem::last_write_time(path,file_error);
    const auto size = file_error ? 0 : std::filesystem::file_size(path,file_error);
    if (file_error) throw std::runtime_error("Missing or unreadable source — use Relink Image to repair");
    if (!reread) {
      // A source kept on disk is its file: another size or time is a new revision, which the
      // digest check below accepts only when its content is unchanged.
      if (size != original->file_size || modified.time_since_epoch().count() != original->file_time)
        original = on_disk_original(size, modified);
    } else if (keep_on_disk(size)) {
      original = on_disk_original(size, modified);
    } else {
      if (size == 0 || size > core::image_limits::source_bytes)
        throw std::runtime_error("Image source exceeds the 1152 MiB limit or is empty");
      auto bytes = std::make_shared<core::ImageOriginal>();
      std::ifstream file(path, std::ios::binary);
      if (!file) throw std::runtime_error("Missing image: " + intent.locator);
      bytes->bytes.resize(static_cast<std::size_t>(size));
      for (std::size_t offset = 0; offset < bytes->bytes.size();) {
        cancelled();
        const auto count = std::min<std::size_t>(1024 * 1024, bytes->bytes.size()-offset);
        file.read(reinterpret_cast<char*>(bytes->bytes.data()+offset),static_cast<std::streamsize>(count));
        if (!file) throw std::runtime_error("Image changed while reading");
        offset += count;
      }
      original = std::move(bytes);
      if (std::filesystem::last_write_time(path)!=modified)
        throw std::runtime_error("Image changed during preparation; retry Update Image");
    }
    if (memo && reread) memo->files.emplace(intent.locator, original);
  }
  cancelled();
  if (!hash) return;
  std::string digest;
  if (memo) for (const auto& [source, known] : memo->digests) if (source == original) { digest = known; break; }
  if (digest.empty()) {
    digest = source_digest(*original, path, stop);
    if (memo) memo->digests.emplace_back(original, digest);
  }
  if (!accept_changes && !intent.digest.empty() && digest != intent.digest)
    throw std::runtime_error("Changed image; use Update Image or Relink to accept: " + intent.locator);
  intent.digest = digest;
  intent.original = original;
  if (intent.asset.text().empty()) intent.asset = core::make_uuid_v7();
}
PreparedImage ImageLinkJob::prepare(core::ImageIntent intent, bool accept_changes,
                                    std::stop_token stop, const Cache& cache, SourceMemo* memo, bool defer_video_audio) {
  const auto cancelled = [&] { if (stop.stop_requested()) throw std::runtime_error("Cancelled"); };
  cancelled();
  auto path = std::filesystem::path(std::u8string(intent.locator.begin(), intent.locator.end()));
  if (path.filename() == "take.json") {
    path = path.parent_path()/"video.webm";
    intent.locator = path.string();
  }
  auto extension = path.extension().string();
  std::ranges::transform(extension, extension.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  // A glTF reference's splat objects link the same .gltf/.glb file.
  if (intent.splat || (!intent.gltf && is_splat_file(extension)))
    return prepare_splat_reference(std::move(intent), accept_changes, stop);
  if (intent.gltf || extension==".gltf" || extension==".glb")
    return prepare_gltf_reference(std::move(intent),accept_changes,stop);
  const bool video_file = extension == ".webm" || extension == ".mp4" || extension == ".mov" || extension == ".mkv" ||
      extension == ".avi" || extension == ".ivf" || extension == ".m4v" || extension == ".ogv" ||
      extension == ".mpeg" || extension == ".mpg" || extension == ".mxf" || extension == ".mts" || extension == ".m2ts";
  const bool audio_file = extension == ".wav" || extension == ".wave" || extension == ".flac" ||
      extension == ".ogg" || extension == ".oga" || extension == ".opus";
  // Stream from Disk scans (Stage 12a) decode on demand; nothing is read or kept here.
  if (intent.streamed && !intent.video) {
    if (accept_changes) {
      // Update Image and Relink accept the file as it is now, so output's identity check passes.
      const auto stamp = [&] {
        return std::pair{std::filesystem::last_write_time(path), std::filesystem::file_size(path)};
      };
      const auto before = stamp();
      std::uint64_t total{};
      auto digest = file_digest(path, stop, total);
      if (stamp() != before || total != before.second)
        throw std::runtime_error("Scan changed while it was read; retry Update Image");
      intent.digest = std::move(digest);
    }
    if (accept_changes || !intent.video_source) { intent.original.reset(); intent.video_source = open_scan_still(intent); }
    auto pixels = std::make_shared<core::ImagePixels>();
    pixels->status = "Stream from Disk";
    return {std::move(intent), std::move(pixels)};
  }
  if (intent.video || video_file || audio_file) {
#ifdef VECTO_VIDEO_MEDIA
    const bool sequence = application::is_image_sequence(intent);
    if (sequence && !accept_changes && intent.video_source && application::image_sequence_source_current(intent))
      return {intent, sequence_pixels(intent)};
    if (!sequence && !accept_changes && intent.video_source) {
      if (intent.audio_pending && !defer_video_audio) application::prepare_video_audio(intent, stop);
      return {intent, intent.video_source->frame(0, true)};
    }
    if (!accept_changes && intent.audio_source) return {intent, std::make_shared<core::ImagePixels>()};
    std::error_code file_error;
    if (!std::filesystem::exists(path, file_error))
      throw std::runtime_error("Missing or unreadable source — use Relink Image to repair");
    if (sequence && accept_changes) application::refresh_image_sequence_range(intent);
    auto prepared = audio_file && !intent.video ? application::open_editorial_audio(intent, stop) :
        application::prepare_video_media(intent, stop, defer_video_audio);
    if (sequence && intent.video->editorial->sequence->missing != core::ImageSequenceMissing::error) {
      // A render still in progress changes its folder; these modes take the frames as they come,
      // and a loaded document keeps the identity it was saved with.
      if (!accept_changes && !intent.digest.empty()) prepared.digest = intent.digest;
    } else if (!accept_changes && !intent.digest.empty() && intent.digest != prepared.digest) {
      throw std::runtime_error("Changed media; use Update Media or Relink to accept: " + intent.locator);
    }
    if (intent.video && !intent.video->take_id.empty() && (!prepared.recording_source ||
        (!accept_changes && (intent.video->take_id != prepared.video->take_id || intent.video->input_digest != prepared.video->input_digest))))
      throw std::runtime_error("Missing or changed recording input — relink a complete take");
    if (intent.video) {
      prepared.video->start_seconds = intent.video->start_seconds;
      prepared.video->source_in = intent.video->source_in; prepared.video->source_out = intent.video->source_out;
      if (!core::valid_image(prepared)) throw std::runtime_error("Replacement take does not cover the edited source range");
    }
    if (intent.asset.text().empty()) intent.asset = prepared.asset;
    if (!intent.video && core::is_editorial_audio(prepared)) {
      intent.width = prepared.width; intent.height = prepared.height;
    }
    intent.digest = std::move(prepared.digest); intent.video = prepared.video;
    intent.interpretation = std::move(prepared.interpretation);
    // A sequence's frames honor its pass's settings; other media follow their stream.
    if (!sequence) {
      intent.input_space = core::ImageInputSpace::automatic;
      intent.alpha = core::ImageAlpha::automatic;
    } else {
      intent.width = prepared.width;
      intent.height = prepared.height;
    }
    intent.original.reset(); intent.video_source = std::move(prepared.video_source);
    intent.recording_source = std::move(prepared.recording_source);
    intent.audio_source = std::move(prepared.audio_source);
    intent.audio_pending = prepared.audio_pending; intent.audio_error = std::move(prepared.audio_error);
    if (sequence) {
      auto pixels = sequence_pixels(intent);
      return {std::move(intent), std::move(pixels)};
    }
    const auto pixels = intent.video_source ? intent.video_source->frame(0, true) : std::make_shared<const core::ImagePixels>();
    return {std::move(intent), pixels};
#else
    throw std::runtime_error("Video/audio decoding is unavailable in this build");
#endif
  }
  read_source(intent,path,accept_changes,stop,memo);
  const auto original = intent.original;
  // A placed or updated multichannel EXR shows one pass: the first (normally the
  // beauty) until another is chosen. Loading keeps the stored choice.
  if (accept_changes && intent.pass.empty() && !intent.layer)
    if (const auto passes = image_passes(intent); passes.size() > 1 || (passes.size() == 1 && passes.front().kind == "cryptomatte"))
      intent.pass = passes.front().name;
  const auto key = core::image_content_key(intent);
  // An automatic interpretation must not change silently when pixels are re-read.
  const auto accept = [&](std::shared_ptr<const core::ImagePixels> pixels) -> PreparedImage {
    if (!accept_changes && intent.input_space==core::ImageInputSpace::automatic &&
        !intent.interpretation.empty() && intent.interpretation!=pixels->interpretation)
      throw std::runtime_error("Image interpretation changed; assign an explicit input space");
    intent.interpretation=pixels->interpretation; return {std::move(intent),std::move(pixels)};
  };
  if (const auto found = cache.find(key); found != cache.end() && !found->second->interpretation.empty())
    return accept(found->second);
  if (memo && !intent.pass.empty())
    if (const auto found = memo->decoded_passes.find(key); found != memo->decoded_passes.end()) return accept(found->second);
  const auto input = input_space(intent);
  const auto alpha = static_cast<image_io::InputAlpha>(intent.alpha);
  if (intent.pass.empty()) {
    if (!original->on_disk())
      return accept(pixels_of(image_io::decode(original->bytes,input,decode_limits(),stop,intent.locator,
                                               image_io::PixelStorage::half,intent.layer,alpha)));
    auto decoded = image_io::decode(path,input,decode_limits(),stop,intent.locator,image_io::PixelStorage::half,
                                    intent.layer,alpha);
    check_unchanged(*original, path);
    return accept(pixels_of(std::move(decoded)));
  }
  // One read of the file for every pass this batch requested from it.
  std::vector<image_io::ExrPassRequest> requests{{intent.pass, alpha}};
  std::vector<std::string> keys{key};
  if (memo) if (const auto group = memo->passes.find(pass_group(intent)); group != memo->passes.end())
    for (const auto& [name, sibling_alpha] : group->second) {
      auto sibling = intent; sibling.pass = name; sibling.alpha = sibling_alpha;
      auto sibling_key = core::image_content_key(sibling);
      if (std::ranges::find(keys, sibling_key) == keys.end() && !cache.contains(sibling_key) &&
          !memo->decoded_passes.contains(sibling_key)) {
        requests.push_back({name, static_cast<image_io::InputAlpha>(sibling_alpha)});
        keys.push_back(std::move(sibling_key));
      }
    }
  auto decoded = decode_passes(*original,path,requests,input,stop);
  cancelled();
  auto pixels = pixels_of(std::move(decoded));
  for (std::size_t n = 1; n < requests.size(); ++n) memo->decoded_passes.emplace(keys[n],std::move(pixels[n]));
  return accept(std::move(pixels.front()));
}
std::shared_ptr<const core::ImagePixels> ImageLinkJob::convert_srgb8(
    std::span<const std::uint8_t> rgba, std::uint32_t width, std::uint32_t height, std::size_t stride, bool alpha,
    std::stop_token stop) {
  return pixels_of(image_io::decode_untagged_srgb8(rgba, width, height, stride, alpha, decode_limits(), std::move(stop)));
}
void ImageLinkJob::start(std::vector<core::ImageIntent> requests, bool accept_changes, Cache cache, bool detect_render_passes,
                         MediaResourceRequest resources, SourceStep generate, double sequence_rate,
                         std::vector<core::Uuid> undecoded) {
  if (worker_.joinable()) { worker_.request_stop(); worker_.join(); }
  { std::lock_guard lock(mutex_); result_.reset(); }
  worker_ = std::jthread([this,requests=std::move(requests),accept_changes,cache=std::move(cache),detect_render_passes,
                          resources=std::move(resources),generate=std::move(generate),sequence_rate,undecoded=std::move(undecoded)]
                         (std::stop_token stop) mutable {
    ImageJobResult result;
    try {
      if (generate) {
        auto generated = generate(stop);
        if (generated.pixels)
          cache.insert_or_assign(core::image_content_key(generated.intent), std::move(generated.pixels));
        requests.push_back(std::move(generated.intent));
      }
      if (!resources.directory.empty()) {
        result.owned_sources = std::make_shared<MediaSourceResources>(std::move(resources.directory));
        result.owned_sources->prepare(requests, resources.targets, stop);
      }
      std::size_t total{}, source_bytes{};
      std::unordered_map<std::string,std::shared_ptr<const core::ImageOriginal>> originals;
      SourceMemo memo;
      const auto account_source = [&](PreparedImage& prepared) {
        if (const auto found = originals.find(prepared.intent.digest); found != originals.end())
          prepared.intent.original = found->second;
        else if (prepared.intent.original) {
          source_bytes+=prepared.intent.original->bytes.size();
          if (source_bytes>core::image_limits::retained_source_budget())
            throw std::runtime_error("Image source batch exceeds the " +
                core::image_limits::budget_text(core::image_limits::retained_source_budget()) + " limit");
          originals.emplace(prepared.intent.digest,prepared.intent.original);
        }
      };
      for (const auto& request : requests) if (!request.pass.empty()) memo.request_pass(request);
      for (const auto& [key,pixels] : cache) total += core::image_pixel_bytes(*pixels);
      // Generated pixels arrive cached, so the batch loop below does not account for them.
      if (generate && total > core::image_limits::decoded_budget())
        throw std::runtime_error("Image batch exceeds the " +
            core::image_limits::budget_text(core::image_limits::decoded_budget()) + " decoded image limit");
      std::vector<std::string> placed_sequences;
      for (auto& request : requests) {
        if (std::ranges::find(undecoded, request.id) != undecoded.end()) {
          PreparedImage prepared{std::move(request), {}};
          read_source(prepared.intent, locator_path(prepared.intent.locator), accept_changes, stop, &memo);
          account_source(prepared);
          result.undecoded.push_back(std::move(prepared.intent));
          continue;
        }
#ifdef VECTO_VIDEO_MEDIA
        // Numbered EXR frames become one clip, however many of them were chosen.
        if (detect_render_passes && render_pass_candidate(request)) {
          const auto path = std::filesystem::path(std::u8string(request.locator.begin(), request.locator.end()));
          if (const auto detected = application::detect_exr_sequence(path, sequence_rate)) {
            const auto identity = application::utf8_path_text(detected->directory) + "\n" +
                detected->sequence.prefix + "\n" + detected->sequence.suffix;
            if (std::ranges::find(placed_sequences, identity) != placed_sequences.end()) continue;
            placed_sequences.push_back(identity);
            const auto file = path.filename().u8string();
            const bool custom_name = !request.name.empty() && request.name != std::string(file.begin(), file.end());
            auto clip = application::image_sequence_request(request, *detected);
            if (custom_name) clip.name = request.name;
            clip.asset = core::make_uuid_v7();
            clip.digest.assign(64, '0');  // The frames' digest once they are read.
            if (prepare_sequence_passes(clip, custom_name, stop, result)) continue;
            request = std::move(clip);
          }
        }
#endif
        if (detect_render_passes && render_pass_candidate(request) &&
            prepare_render_passes(request,stop,cache,memo,result,total)) {
          for (auto& prepared : result.pass_images) account_source(prepared);
          continue;
        }
        PreparedImage prepared;
        try { prepared = prepare(request,accept_changes,stop,cache,&memo,true); }
        catch (const std::exception& error) {
          if (accept_changes || stop.stop_requested()) throw;
          auto placeholder = std::make_shared<core::ImagePixels>();
          placeholder->status = error.what();
          prepared = {request,std::move(placeholder)};
#ifdef VECTO_VIDEO_MEDIA
          // A sequence that cannot open under its settings shows and exports nothing from an older source.
          if (application::is_image_sequence(prepared.intent)) prepared.intent.video_source.reset();
#endif
        }
        account_source(prepared);
        const auto key = core::image_content_key(prepared.intent);
        if (!cache.contains(key)) {
          total += core::image_pixel_bytes(*prepared.pixels);
          if (total > core::image_limits::decoded_budget())
            throw std::runtime_error("Image batch exceeds the " +
                core::image_limits::budget_text(core::image_limits::decoded_budget()) + " decoded image limit");
          cache.emplace(key,prepared.pixels);
        }
        result.images.push_back(std::move(prepared));
      }
    } catch (const std::exception& error) { result.error = error.what(); }
    result.cancelled = stop.stop_requested();
    std::lock_guard lock(mutex_); result_ = std::move(result);
  });
}
#ifdef VECTO_VIDEO_MEDIA
// Plans a sequence whose frames store light passes as a Render Passes group: only the first frame's
// headers are read here, and each image opens a view on the frames they all share.
bool ImageLinkJob::prepare_sequence_passes(core::ImageIntent& clip, bool custom_name, std::stop_token stop,
                                           ImageJobResult& result) {
  const auto opened = application::open_image_sequence(clip, stop);
  clip.width = opened.width;
  clip.height = opened.height;
  const auto first = application::image_sequence_passes(opened);
  // A multichannel frame with nothing to rebuild shows its first pass, as a placed still does.
  const bool layered = first.size() > 1 || (first.size() == 1 && first.front().cryptomatte);
  if (layered) clip.pass = first.front().name;
  if (first.size() < 2) return false;
  std::optional<core::RenderPassPlacement> placement;
  try {
    auto source = clip;
    source.pass.clear();
    placement = application::plan_render_passes(first, source);
  } catch (const std::exception&) {
    return false;
  }
  const auto open_pass = [&](core::ImageIntent& image) {
    image = application::open_image_sequence(image, stop);
    result.pass_images.push_back({image, sequence_pixels(image)});
  };
  if (placement->alpha) open_pass(*placement->alpha);
  for (auto& light : placement->light) open_pass(light);
  for (auto& filter : placement->filters) {
    open_pass(filter.filter);
    for (auto& light : filter.lighting) open_pass(light);
  }
  for (auto& utility : placement->utility) open_pass(utility);
  // A name other than the file's (an asset or a script's) names the group.
  if (custom_name) placement->name = clip.name;
  result.render_passes.push_back(std::move(*placement));
  return true;
}
#endif
bool ImageLinkJob::render_pass_candidate(const core::ImageIntent& request) {
  auto extension = std::filesystem::path(std::u8string(request.locator.begin(), request.locator.end())).extension().string();
  std::ranges::transform(extension, extension.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  return extension == ".exr" && request.pass.empty() && !request.layer && !request.video && !request.gltf &&
         !request.streamed;
}
bool ImageLinkJob::prepare_render_passes(const core::ImageIntent& request, std::stop_token stop, const Cache& cache,
                                         SourceMemo& memo, ImageJobResult& result, std::size_t& total) {
  // The light, filter and alpha passes, in decode order.
  const auto decoded_images = [](core::RenderPassPlacement& placement) {
    std::vector<core::ImageIntent*> images;
    if (placement.alpha) images.push_back(&*placement.alpha);
    for (auto& light : placement.light) images.push_back(&light);
    for (auto& filter : placement.filters) {
      images.push_back(&filter.filter);
      for (auto& light : filter.lighting) images.push_back(&light);
    }
    return images;
  };
  auto source = request;
  source.input_space = core::ImageInputSpace::linear_srgb;  // Passes are read as a CG render's linear light.
  const auto path = std::filesystem::path(std::u8string(source.locator.begin(), source.locator.end()));
  // One read of the file. Its digest is computed while the passes decode: the plan comes
  // from the headers, and the decoded passes wait in `memo` until their content keys exist.
  read_source(source,path,true,stop,&memo,false);
  const auto original = memo.files.at(source.locator);
  const bool hashed = std::ranges::any_of(memo.digests, [&](const auto& known) { return known.first == original; });
  std::string digest;
  std::exception_ptr hash_error;
  std::vector<image_io::ExrPass> passes;
  std::optional<core::RenderPassPlacement> unhashed;
  std::vector<std::shared_ptr<const core::ImagePixels>> pixels;
  {
    std::jthread hasher;
    if (!hashed) hasher = std::jthread([&] {
      try { digest = source_digest(*original,path,stop); } catch (...) { hash_error = std::current_exception(); }
    });
    // Without passes or light passes to rebuild, Place keeps the single image (it reports a malformed file).
    try { passes = original->on_disk() ? image_io::read_exr_passes(path) : image_io::read_exr_passes(original->bytes); }
    catch (const std::exception&) { passes.clear(); }
    if (passes.size() > 1)
      try { unhashed = application::plan_render_passes(passes,source); } catch (const std::exception&) { unhashed.reset(); }
    if (unhashed) {
      std::vector<image_io::ExrPassRequest> requests;
      for (const auto* image : decoded_images(*unhashed))
        requests.push_back({image->pass, static_cast<image_io::InputAlpha>(image->alpha)});
      pixels = pixels_of(decode_passes(*original,path,requests,input_space(source),stop));
    }
  }
  if (hash_error) std::rethrow_exception(hash_error);
  if (!hashed) memo.digests.emplace_back(original, std::move(digest));
  if (!unhashed) return false;
  read_source(source,path,true,stop,&memo);
  auto placement = application::plan_render_passes(passes,source);
  // A name other than the file's (an asset or a script's) names the group.
  const auto file = path.filename().u8string();
  if (!request.name.empty() && request.name != std::string(file.begin(), file.end())) placement.name = request.name;
  const auto decoded = decoded_images(placement);
  for (std::size_t n = 0; n < decoded.size(); ++n)
    memo.decoded_passes.emplace(core::image_content_key(*decoded[n]), std::move(pixels[n]));
  for (auto* image : decoded) {
    auto prepared = prepare(*image,false,stop,cache,&memo);
    *image = prepared.intent;
    if (!cache.contains(core::image_content_key(prepared.intent)) &&
        (total += core::image_pixel_bytes(*prepared.pixels)) > core::image_limits::decoded_budget())
      throw std::runtime_error("Render passes exceed the " +
                               core::image_limits::budget_text(core::image_limits::decoded_budget()) + " decoded image limit (" +
                               std::to_string(decoded.size()) + " passes)");
    result.pass_images.push_back(std::move(prepared));
  }
  result.render_passes.push_back(std::move(placement));
  return true;
}
void ImageLinkJob::start_audio(core::ImageIntent image) {
  // Only started after the previous result was delivered; one decode at a time.
  worker_ = std::jthread([this, image = std::move(image)](std::stop_token stop) mutable {
    ImageJobResult result;
    try {
#ifdef VECTO_VIDEO_MEDIA
      application::prepare_video_audio(image, stop);
#else
      image.audio_pending = false; image.audio_error = "Video sound decoding is unavailable in this build";
#endif
    } catch (const std::exception& error) {
      image.audio_pending = false;
      image.audio_error = std::string("Video sound unavailable — ") + error.what();
    }
    result.images.push_back({std::move(image), {}});
    result.cancelled = stop.stop_requested();
    std::lock_guard lock(mutex_); result_ = std::move(result);
  });
}
std::shared_ptr<const core::ImagePixels> ImageLinkJob::decode_still(const std::filesystem::path& path,
                                                                    std::stop_token stop) {
  return pixels_of(image_io::decode(path, image_io::InputSpace::automatic, decode_limits(), stop,
                                    core::reference_utf8_path(path), image_io::PixelStorage::half));
}

std::shared_ptr<const core::ImagePixels> ImageLinkJob::decode_still(std::span<const std::uint8_t> bytes,
                                                                    const std::string& name, std::stop_token stop) {
  return pixels_of(image_io::decode(bytes, image_io::InputSpace::automatic, decode_limits(), stop, name,
                                    image_io::PixelStorage::half));
}

std::optional<ImageJobResult> ImageLinkJob::take() {
  std::lock_guard lock(mutex_); return std::exchange(result_,std::nullopt);
}
} // namespace vecto::ui::windows
