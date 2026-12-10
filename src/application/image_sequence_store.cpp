#include "image_sequence_store.hpp"

#include "recording_input_io.hpp"
#include "vecto/core/compact_image_pixels.hpp"
#include "vecto/core/cryptomatte.hpp"
#include "vecto/core/image_limits.hpp"
#include "vecto/core/memory_watcher.hpp"
#include "vecto/core/motion_tracking.hpp"
#include "vecto/image_io/exr_passes.hpp"
#include "vecto/image_io/image_io.hpp"
extern "C" {
#include <libavutil/mem.h>
#include <libavutil/rational.h>
#include <libavutil/sha.h>
}

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <exception>
#include <fstream>
#include <iomanip>
#include <new>
#include <semaphore>
#include <sstream>
#include <stdexcept>
#include <tuple>

#ifdef __linux__
#include <fcntl.h>
#include <unistd.h>
#endif

namespace vecto::application {
namespace {
using namespace std::chrono_literals;

// A pass that no decode has asked for during this many frames leaves the live set.
constexpr std::uint64_t kLiveRounds = 8;
constexpr auto kWatchInterval = 5s;
// Bytes of each file's start and end that identify it; a render's whole sequence cannot be hashed.
constexpr std::size_t kFingerprintBytes = 64 * 1024;

std::atomic<std::size_t> g_live_bytes{};
std::atomic<int> g_exact_decodes{};
// Each live store. A store leaves in its destructor, so eviction can reach the others while
// holding the lock instead of a reference that could end up destroying one on a worker thread.
struct RegisteredStore final {
  ImageSequenceStore::Spec spec;
  ImageSequenceStore* store{};
  std::weak_ptr<ImageSequenceStore> shared;
};
std::mutex g_registry_mutex;
std::vector<RegisteredStore> g_registry;

std::uint64_t residency_limit() {
  return core::automatic_source_memory_limit(g_live_bytes.load(), core::MemoryWatcher::instance().latest());
}

// A decoded frame stays in memory, so its file's disk cache would only hold the same render twice and
// count against what other programs can use.
void release_disk_cache([[maybe_unused]] const std::filesystem::path& path) {
#ifdef __linux__
  const int file = open(path.c_str(), O_RDONLY | O_CLOEXEC);
  if (file < 0) return;
  (void)posix_fadvise(file, 0, 0, POSIX_FADV_DONTNEED);
  close(file);
#endif
}

// Band decoding already uses the cores; only a large machine gains from parallel frames.
std::counting_semaphore<8>& decode_slots() {
  static std::counting_semaphore<8> slots(
      std::clamp<std::ptrdiff_t>(std::thread::hardware_concurrency() / 24, 1, 8));
  return slots;
}
struct DecodeSlot final {
  DecodeSlot() { decode_slots().acquire(); }
  ~DecodeSlot() { decode_slots().release(); }
  DecodeSlot(const DecodeSlot&) = delete;
  DecodeSlot& operator=(const DecodeSlot&) = delete;
};

class Sha256 final {
 public:
  Sha256() : hash_(av_sha_alloc(), [](AVSHA* p) { av_free(p); }) {
    if (!hash_) throw std::bad_alloc();
    av_sha_init(hash_.get(), 256);
  }
  void add(const void* data, std::size_t size) {
    av_sha_update(hash_.get(), static_cast<const std::uint8_t*>(data), size);
  }
  void add(std::string_view text) { add(text.data(), text.size()); }
  [[nodiscard]] std::string finish() {
    std::array<std::uint8_t, 32> sum{};
    av_sha_final(hash_.get(), sum.data());
    std::ostringstream digest;
    for (const auto byte : sum) digest << std::hex << std::setfill('0') << std::setw(2) << unsigned(byte);
    return digest.str();
  }

 private:
  std::unique_ptr<AVSHA, void (*)(AVSHA*)> hash_;
};

std::string fingerprint(const std::filesystem::path& path, std::uintmax_t size) {
  Sha256 hash;
  std::ifstream input(path, std::ios::binary);
  if (!input) throw std::runtime_error("Unreadable image sequence frame");
  std::vector<char> buffer(std::size_t(std::min<std::uintmax_t>(size, kFingerprintBytes)));
  if (!input.read(buffer.data(), std::streamsize(buffer.size()))) throw std::runtime_error("Unreadable image sequence frame");
  hash.add(buffer.data(), buffer.size());
  if (size > kFingerprintBytes) {
    input.seekg(std::streamoff(size - buffer.size()));
    if (!input.read(buffer.data(), std::streamsize(buffer.size()))) throw std::runtime_error("Unreadable image sequence frame");
    hash.add(buffer.data(), buffer.size());
  }
  return hash.finish();
}

bool is_exr(const std::string& suffix) {
  auto lower = suffix;
  std::ranges::transform(lower, lower.begin(), [](unsigned char c) { return char(std::tolower(c)); });
  return lower.ends_with(".exr");
}

image_io::InputSpace input_space(core::ImageInputSpace space) {
  using enum core::ImageInputSpace;
  return space == srgb ? image_io::InputSpace::assign_srgb
      : space == linear_srgb ? image_io::InputSpace::assign_linear_srgb : image_io::InputSpace::automatic;
}

image_io::Limits frame_limits() {
  image_io::Limits limits;
  limits.working_bytes = std::max(limits.working_bytes, core::image_limits::decoded_budget());
  return limits;
}

// The pixels of one decoded pass, counted against the residency budget while they live.
ImageSequenceStore::Pixels frame_pixels(image_io::DecodedImage decoded, const core::SourceFrameId& id) {
  if (decoded.half_pixels.empty() && !decoded.compact_channels && !decoded.cryptomatte)
    throw std::runtime_error("Image sequence frame requires an explicit input color space");
  auto pixels = std::make_unique<core::ImagePixels>();
  const auto& metadata = decoded.metadata;
  pixels->width = metadata.width;
  pixels->height = metadata.height;
  pixels->source_width = metadata.source_width;
  pixels->source_height = metadata.source_height;
  pixels->orientation = metadata.orientation;
  pixels->data_x = metadata.data_x;
  pixels->data_y = metadata.data_y;
  pixels->full_x = metadata.full_x;
  pixels->full_y = metadata.full_y;
  pixels->full_width = metadata.full_width;
  pixels->full_height = metadata.full_height;
  pixels->interpretation = "Image sequence · managed linear sRGB";
  pixels->status = metadata.warning;
  pixels->nonfinite_pixels = decoded.nonfinite_pixels;
  pixels->source_frame = id;
  pixels->frame_begin = id.seconds();
  pixels->frame_end = id.end_seconds();
  pixels->half_rgba = std::move(decoded.half_pixels);
  // A Cryptomatte layer shows its ID colors; a compact pass stands at its own channel count.
  if (decoded.cryptomatte) pixels->external = core::cryptomatte_colors(std::move(decoded.cryptomatte));
  if (decoded.compact_channels)
    pixels->external = std::make_shared<core::CompactImagePixels>(*pixels, decoded.compact_channels,
                                                                  std::move(decoded.compact_half));
  // Live views draw the preview while the full frame uploads in bands.
  core::attach_image_preview(*pixels);
  const auto bytes = core::image_pixel_bytes(*pixels);
  g_live_bytes += bytes;
  return std::shared_ptr<const core::ImagePixels>(pixels.release(), [bytes](const core::ImagePixels* value) {
    delete value;
    g_live_bytes -= bytes;
  });
}

ImageSequenceStore::Pixels transparent_frame() {
  static const auto pixels = [] {
    auto value = std::make_shared<core::ImagePixels>();
    value->width = value->height = 1;
    value->source_width = value->source_height = 1;
    value->full_width = value->full_height = 1;
    value->half_rgba.assign(1, core::HalfPixel{});
    return std::shared_ptr<const core::ImagePixels>(std::move(value));
  }();
  return pixels;
}
}  // namespace

std::shared_ptr<ImageSequenceStore> ImageSequenceStore::acquire(Spec spec) {
  // Before the registry lock: the watcher holds its own lock while release_memory takes the registry's.
  static const auto watching = core::MemoryWatcher::instance().subscribe(
      core::MemoryWatcher::Holder::source_frames, &ImageSequenceStore::release_memory);
  std::lock_guard lock(g_registry_mutex);
  for (const auto& entry : g_registry)
    if (entry.spec == spec)
      if (auto found = entry.shared.lock()) return found;
  std::shared_ptr<ImageSequenceStore> store(new ImageSequenceStore(spec));
  g_registry.push_back({std::move(spec), store.get(), store});
  return store;
}

ImageSequenceStore::ImageSequenceStore(Spec spec)
    : spec_(std::move(spec)), exr_(is_exr(spec_.sequence.suffix)) {
  files_.resize(spec_.slots);
  for (std::size_t slot = 0; slot < files_.size(); ++slot) {
    files_[slot].name = frame_name(slot);
    const auto& name = files_[slot].name;
    files_[slot].path = spec_.directory / std::filesystem::path(std::u8string(name.begin(), name.end()));
  }
  worker_ = std::jthread([this](std::stop_token stop) { run(stop); });
}

ImageSequenceStore::~ImageSequenceStore() {
  {
    std::lock_guard lock(g_registry_mutex);
    std::erase_if(g_registry, [this](const RegisteredStore& entry) { return entry.store == this; });
  }
  worker_.request_stop();
  wake_.notify_all();
}

std::string ImageSequenceStore::frame_name(std::size_t slot) const {
  const auto& s = spec_.sequence;
  const auto frame = std::int64_t(s.start_frame) + std::int64_t(slot) * s.frame_step;
  std::ostringstream name;
  name << s.prefix;
  if (frame < 0) name << '-' << std::setw(std::max(0, s.padding - 1)) << std::setfill('0') << -frame;
  else name << std::setw(s.padding) << std::setfill('0') << frame;
  name << s.suffix;
  return name.str();
}

std::filesystem::path ImageSequenceStore::frame_path(std::size_t slot) const {
  std::lock_guard lock(mutex_);
  return files_.at(slot).path;
}

std::optional<std::filesystem::path> ImageSequenceStore::first_present_path() const {
  std::lock_guard lock(mutex_);
  const auto found = std::ranges::find_if(files_, [](const FrameFile& file) { return file.present; });
  if (found == files_.end()) return std::nullopt;
  return found->path;
}

std::string ImageSequenceStore::rescan(std::stop_token stop) {
  std::vector<FrameFile> files;
  {
    std::lock_guard lock(mutex_);
    files = files_;
  }
  const bool first_scan = std::ranges::none_of(files, [](const FrameFile& file) { return file.scanned; });
  const bool strict = spec_.sequence.missing == core::ImageSequenceMissing::error;
  std::vector<std::size_t> changed;
  Sha256 digest;
  std::uintmax_t total{};
  std::size_t present{};
  for (std::size_t slot = 0; slot < files.size(); ++slot) {
    if (stop.stop_requested()) throw std::runtime_error("Cancelled");
    auto& file = files[slot];
    std::error_code error;
    const auto modified = std::filesystem::last_write_time(file.path, error);
    const auto size = error ? 0 : std::filesystem::file_size(file.path, error);
    const bool exists = !error && size > 0;
    if (!exists && strict) throw std::runtime_error("Missing image sequence frame: " + file.name);
    const bool same = exists && file.scanned && file.modified == modified && file.size == size;
    const bool was_present = file.present;
    if (exists && !same) {
      // Other formats stay small enough for a full hash; a render's frames are identified by
      // their ends and size so that opening a long sequence stays fast.
      if (!exr_ && size > (64ULL << 20)) throw std::runtime_error("Image sequence exceeds source preparation limits");
      file.fingerprint = exr_ ? fingerprint(file.path, size) : recording_digest(file.path, stop);
      if (std::filesystem::last_write_time(file.path) != modified)
        throw std::runtime_error("Image sequence changed during preparation");
      file.modified = modified;
      file.size = size;
      file.rejected.reset();
      file.defects.reset();
      file.scanned = true;
    }
    file.arriving.reset();
    file.present = exists && !(file.rejected && *file.rejected == std::pair{modified, size});
    if (was_present != file.present || (exists && !same && !first_scan)) changed.push_back(slot);
    if (exists) {
      total += size;
      if (!exr_ && total > (32ULL << 30)) throw std::runtime_error("Image sequence exceeds source preparation limits");
      ++present;
      digest.add(file.name);
      digest.add(&file.size, sizeof(file.size));
      digest.add(file.fingerprint);
    } else {
      file.scanned = false;
      file.fingerprint.clear();
    }
  }
  if (!present) throw std::runtime_error("The image sequence has no frames in " + spec_.directory.string());
  std::lock_guard lock(mutex_);
  for (std::size_t slot = 0; slot < files.size(); ++slot) {
    const auto& scanned = files[slot];
    auto& file = files_[slot];
    file.modified = scanned.modified;
    file.size = scanned.size;
    file.present = scanned.present;
    file.scanned = scanned.scanned;
    file.fingerprint = scanned.fingerprint;
    file.rejected = scanned.rejected;
    file.arriving.reset();
  }
  for (const auto slot : changed) {
    if (displayed_ && displayed_->file == slot) displayed_.reset();
    std::erase_if(resident_, [slot](const auto& frame) { return frame->file == slot; });
  }
  if (!changed.empty()) {
    passes_.reset();
    size_.reset();
  }
  if (!changed.empty() && !first_scan) {
    ++content_revision_;
    ++revision_;
  }
  attempted_.reset();
  return digest.finish();
}

void ImageSequenceStore::ensure_scanned(std::stop_token stop) {
  {
    std::lock_guard lock(mutex_);
    if (std::ranges::any_of(files_, [](const FrameFile& file) { return file.scanned; })) return;
  }
  (void)rescan(stop);
}

std::optional<std::size_t> ImageSequenceStore::shown_slot(std::size_t slot) const {
  std::lock_guard lock(mutex_);
  return resolve_locked(slot);
}

std::pair<std::uint32_t, std::uint32_t> ImageSequenceStore::frame_size(std::stop_token stop) {
  {
    std::lock_guard lock(mutex_);
    if (size_) return *size_;
  }
  std::pair<std::uint32_t, std::uint32_t> size;
  if (exr_) {
    const auto stored = passes();
    if (stored.empty()) throw std::runtime_error("The image sequence frame stores no image");
    size = {stored.front().width, stored.front().height};
  } else {
    const auto pixels = wait_frame(0, {}, stop);
    size = {pixels->width, pixels->height};
  }
  std::lock_guard lock(mutex_);
  size_ = size;
  return size;
}

std::vector<image_io::ExrPass> ImageSequenceStore::passes() {
  if (!exr_) return {};
  {
    std::lock_guard lock(mutex_);
    if (passes_) return *passes_;
  }
  const auto first = first_present_path();
  if (!first) return {};
  auto read = image_io::read_exr_passes(*first);
  std::lock_guard lock(mutex_);
  passes_ = read;
  return read;
}

std::optional<core::SourceImageDomain> ImageSequenceStore::domain() const {
  std::lock_guard lock(mutex_);
  return domain_;
}

std::string ImageSequenceStore::error() const {
  std::lock_guard lock(mutex_);
  return error_;
}

core::ImageSequenceReport ImageSequenceStore::report() const {
  std::lock_guard lock(mutex_);
  core::ImageSequenceReport report;
  report.frames = files_.size();
  report.beyond = beyond_;
  const auto& s = spec_.sequence;
  for (std::size_t slot = 0; slot < files_.size(); ++slot) {
    const auto& file = files_[slot];
    const auto number = std::int64_t(s.start_frame) + std::int64_t(slot) * s.frame_step;
    if (!file.present) report.missing.push_back(number);
    else if (!file.defects) report.unchecked.push_back(number);
    else if (*file.defects) report.defective.emplace_back(number, *file.defects);
  }
  return report;
}

std::optional<std::size_t> ImageSequenceStore::resolve_locked(std::size_t slot) const {
  if (files_.at(slot).present) return slot;
  using enum core::ImageSequenceMissing;
  switch (spec_.sequence.missing) {
    case error:
      throw std::runtime_error("Missing image sequence frame: " + files_[slot].name);
    case transparent:
      return std::nullopt;
    case hold:
      break;
  }
  // The previous available frame; before the first one, the first one.
  for (std::size_t n = slot; n-- > 0;)
    if (files_[n].present) return n;
  for (std::size_t n = slot + 1; n < files_.size(); ++n)
    if (files_[n].present) return n;
  return std::nullopt;
}

std::shared_ptr<ImageSequenceStore::Frame> ImageSequenceStore::resident_locked(std::size_t file) {
  const auto found = std::ranges::find_if(resident_, [file](const auto& frame) { return frame->file == file; });
  if (found == resident_.end()) return nullptr;
  resident_.splice(resident_.begin(), resident_, found);
  return resident_.front();
}

void ImageSequenceStore::touch_locked(const SequencePass& pass) {
  if (live_.insert_or_assign(pass, round_).second) ++live_version_;
}

// The passes a decode of `file` should read: everything live that is not already resident or
// being read.
std::vector<SequencePass> ImageSequenceStore::wanted_locked(std::size_t file) {
  ++round_;
  std::erase_if(live_, [this](const auto& entry) { return entry.second + kLiveRounds < round_; });
  const auto frame = resident_locked(file);
  const auto reading = in_flight_.find(file);
  std::vector<SequencePass> wanted;
  for (const auto& [live, stamp] : live_) {
    if (frame && frame->passes.contains(live)) continue;
    if (reading != in_flight_.end() && reading->second.contains(live)) continue;
    wanted.push_back(live);
  }
  return wanted;
}

void ImageSequenceStore::publish_locked(std::size_t file, std::vector<std::pair<SequencePass, Pixels>> decoded) {
  auto frame = resident_locked(file);
  if (!frame) {
    frame = std::make_shared<Frame>();
    frame->file = file;
    resident_.push_front(frame);
  }
  std::size_t bytes{};
  auto& defects = files_.at(file).defects;
  for (auto& [pass, pixels] : decoded) {
    if (!domain_) domain_ = core::tracking_image_domain(*pixels);
    defects = std::max(defects.value_or(0), pixels->nonfinite_pixels);
    frame->passes.insert_or_assign(pass, std::move(pixels));
  }
  for (const auto& [pass, pixels] : frame->passes) bytes += core::image_pixel_bytes(*pixels);
  frame_bytes_ = bytes;
}

// Frames on no screen leave, least recently used first, until the store is back within the limit. They
// are freed after the lock: unmapping a frame must not hold up a request for one on the UI thread.
void ImageSequenceStore::evict_to(std::uint64_t limit, std::size_t incoming_bytes) {
  std::list<std::shared_ptr<Frame>> leaving;
  std::lock_guard lock(mutex_);
  auto held = std::uint64_t(g_live_bytes.load());
  while (held + incoming_bytes > limit && resident_.size() > 1) {
    auto victim = std::prev(resident_.end());
    if (*victim == displayed_) {
      if (victim == resident_.begin()) break;
      victim = std::prev(victim);
    }
    if (victim == resident_.begin()) break;
    for (const auto& [pass, pixels] : (*victim)->passes) {
      const auto bytes = core::image_pixel_bytes(*pixels);
      held -= std::min<std::uint64_t>(held, bytes);
    }
    leaving.splice(leaving.end(), resident_, victim);
  }
}

std::uint64_t ImageSequenceStore::release_memory(std::uint64_t bytes) {
  if (!bytes) return 0;
  const std::uint64_t before = g_live_bytes.load();
  const auto limit = before > bytes ? before - bytes : 0;
  std::lock_guard lock(g_registry_mutex);
  for (const auto& entry : g_registry) {
    if (g_live_bytes.load() <= limit) break;
    entry.store->evict_to(limit, 0);
  }
  const std::uint64_t after = g_live_bytes.load();
  return before > after ? before - after : 0;
}

// Room for a frame about to be read: this store's old frames first, then other sequences'.
void ImageSequenceStore::admit(std::size_t bytes, bool exact) {
  const auto limit = residency_limit();
  evict_to(limit, bytes);
  if (g_live_bytes.load() + bytes <= limit) return;
  {
    std::lock_guard lock(g_registry_mutex);
    for (const auto& entry : g_registry) {
      if (entry.store != this) entry.store->evict_to(limit, bytes);
      if (g_live_bytes.load() + bytes <= limit) return;
    }
  }
  // Exact decodes running at once are playback lanes: one gives way until another finishes. A lone
  // decode continues, so the excess stays bounded by the frame it replaces.
  if (exact && g_exact_decodes.load() > 1)
    throw core::VideoFrameBudgetExhausted("Image sequence frames reached the memory limit");
}

std::vector<std::pair<SequencePass, ImageSequenceStore::Pixels>> ImageSequenceStore::decode_passes(
    std::size_t file, const std::vector<SequencePass>& passes, bool exact, std::stop_token stop) {
  if (stop.stop_requested()) throw std::runtime_error("Cancelled");
  std::filesystem::path path;
  std::filesystem::file_time_type modified;
  std::uintmax_t size{};
  std::size_t estimate{};
  {
    std::lock_guard lock(mutex_);
    path = files_.at(file).path;
    modified = files_[file].modified;
    size = files_[file].size;
    estimate = frame_bytes_;
  }
  const auto current = std::filesystem::last_write_time(path);
  const auto current_size = std::filesystem::file_size(path);
  if (current != modified || current_size != size) {
    if (spec_.sequence.missing == core::ImageSequenceMissing::error)
      throw std::runtime_error("Image sequence changed; use Update Image or Relink");
    // A render overwrote this frame. Tolerant modes take the new file.
    std::lock_guard lock(mutex_);
    files_[file].modified = current;
    files_[file].size = current_size;
    files_[file].defects.reset();
    ++content_revision_;
    modified = current;
  }
  admit(estimate, exact);
  const auto& s = spec_.sequence;
  const auto first = std::int64_t(s.start_frame) + std::int64_t(file) * s.frame_step;
  const auto rate = av_d2q(s.rate, 1000000);
  const core::SourceFrameId id{first, first + s.frame_step, rate.den, rate.num, 0, s.start_frame};

  std::vector<image_io::DecodedImage> decoded;
  std::vector<SequencePass> order;
  const auto space = input_space(spec_.space);
  {
    DecodeSlot slot;
    if (stop.stop_requested()) throw std::runtime_error("Cancelled");
    if (exr_) {
      std::vector<image_io::ExrPassRequest> named;
      for (const auto& pass : passes)
        if (!pass.pass.empty()) {
          named.push_back({pass.pass, static_cast<image_io::InputAlpha>(pass.alpha)});
          order.push_back(pass);
        }
      if (!named.empty())
        decoded = image_io::decode_exr_passes(path, named, space, frame_limits(), stop, image_io::PixelStorage::half);
    }
    for (const auto& pass : passes) {
      if (exr_ && !pass.pass.empty()) continue;
      const auto alpha = static_cast<image_io::InputAlpha>(pass.alpha);
      if (exr_) {
        decoded.push_back(image_io::decode(path, space, frame_limits(), stop, path.extension().string(),
                                           image_io::PixelStorage::half, 0, alpha));
      } else {
        std::ifstream input(path, std::ios::binary);
        std::vector<std::uint8_t> bytes(static_cast<std::size_t>(size));
        if (!input.read(reinterpret_cast<char*>(bytes.data()), std::streamsize(bytes.size())))
          throw std::runtime_error("Missing image sequence frame");
        decoded.push_back(image_io::decode(bytes, space, frame_limits(), stop, path.extension().string(),
                                           image_io::PixelStorage::half, 0, alpha));
      }
      order.push_back(pass);
    }
  }
  if (exr_) release_disk_cache(path);
  std::vector<std::pair<SequencePass, Pixels>> result;
  std::vector<Pixels> pixels(decoded.size());
  std::vector<std::exception_ptr> errors(decoded.size());
  {
    // Each decoded pass builds its preview on its own thread.
    std::vector<std::jthread> threads;
    threads.reserve(decoded.size());
    for (std::size_t n = 0; n < decoded.size(); ++n)
      threads.emplace_back([&, n] {
        try {
          pixels[n] = frame_pixels(std::move(decoded[n]), id);
        } catch (...) {
          errors[n] = std::current_exception();
        }
      });
  }
  for (const auto& error : errors)
    if (error) std::rethrow_exception(error);
  if (std::filesystem::last_write_time(path) != modified) throw std::runtime_error("Image sequence changed during decoding");
  for (std::size_t n = 0; n < pixels.size(); ++n) result.emplace_back(order[n], std::move(pixels[n]));
  return result;
}

// A frame that fails to decode in a tolerant mode counts as missing until the file changes.
void ImageSequenceStore::reject_locked(std::size_t file) {
  auto& entry = files_.at(file);
  std::error_code error;
  const auto modified = std::filesystem::last_write_time(entry.path, error);
  const auto size = error ? 0 : std::filesystem::file_size(entry.path, error);
  entry.present = false;
  entry.rejected = std::pair{modified, size};
  entry.arriving.reset();
  ++content_revision_;
}

ImageSequenceStore::Pixels ImageSequenceStore::wait_frame(std::size_t slot, const SequencePass& pass, std::stop_token stop) {
  std::unique_lock lock(mutex_);
  for (;;) {
    if (stop.stop_requested()) throw std::runtime_error("Cancelled");
    touch_locked(pass);
    const auto file = resolve_locked(slot);
    if (!file) {
      if (spec_.sequence.missing == core::ImageSequenceMissing::transparent) return transparent_frame();
      throw std::runtime_error("The image sequence has no frames");
    }
    if (const auto frame = resident_locked(*file); frame && frame->passes.contains(pass)) return frame->passes.at(pass);
    if (const auto reading = in_flight_.find(*file); reading != in_flight_.end() && reading->second.contains(pass)) {
      decoded_.wait(lock);
      continue;
    }
    const auto wanted = wanted_locked(*file);
    auto& reading = in_flight_[*file];
    reading.insert(wanted.begin(), wanted.end());
    const auto content_revision = content_revision_.load();
    lock.unlock();
    ++g_exact_decodes;
    std::vector<std::pair<SequencePass, Pixels>> decoded;
    std::exception_ptr failure;
    try {
      decoded = decode_passes(*file, wanted, true, stop);
    } catch (...) {
      failure = std::current_exception();
    }
    --g_exact_decodes;
    lock.lock();
    auto& flight = in_flight_[*file];
    for (const auto& value : wanted) flight.erase(value);
    if (flight.empty()) in_flight_.erase(*file);
    if (content_revision != content_revision_.load()) {
      decoded_.notify_all();
      continue;
    }
    if (failure) {
      decoded_.notify_all();
      const bool tolerant = spec_.sequence.missing != core::ImageSequenceMissing::error;
      if (!tolerant || stop.stop_requested()) std::rethrow_exception(failure);
      try {
        std::rethrow_exception(failure);
      } catch (const core::VideoFrameBudgetExhausted&) {
        throw;
      } catch (const std::exception&) {
        reject_locked(*file);
        ++revision_;
      }
      continue;
    }
    publish_locked(*file, std::move(decoded));
    decoded_.notify_all();
  }
}

ImageSequenceStore::Pixels ImageSequenceStore::held_frame(std::size_t slot, const SequencePass& pass, bool* exact) {
  std::lock_guard lock(mutex_);
  touch_locked(pass);
  // What the screen keeps until the frame lands: the frame on it, else the newest decoded one.
  const auto held = [&]() -> Pixels {
    if (displayed_)
      if (const auto found = displayed_->passes.find(pass); found != displayed_->passes.end()) return found->second;
    for (const auto& frame : resident_)
      if (const auto found = frame->passes.find(pass); found != frame->passes.end()) return found->second;
    return nullptr;
  };
  std::optional<std::size_t> file;
  try {
    file = resolve_locked(slot);
  } catch (const std::exception& failure) {
    error_ = failure.what();
    if (exact) *exact = false;
    return held();
  }
  if (!file) {
    if (exact) *exact = true;
    return transparent_frame();
  }
  if (const auto frame = resident_locked(*file); frame && frame->passes.contains(pass)) {
    displayed_ = frame;
    if (exact) *exact = true;
    return frame->passes.at(pass);
  }
  if (exact) *exact = false;
  const std::pair attempt{*file, live_version_};
  if (attempted_ != attempt) {
    requested_ = *file;
    wake_.notify_all();
  }
  return held();
}

// Frames that appear while the document is open: a missing file counts once it has stopped
// changing between two looks (a renderer may still be writing it), and frames past the range are
// counted for the inspector.
void ImageSequenceStore::watch() {
  const auto& s = spec_.sequence;
  std::vector<std::pair<std::size_t, std::filesystem::path>> absent;
  {
    std::lock_guard lock(mutex_);
    for (std::size_t slot = 0; slot < files_.size(); ++slot)
      if (!files_[slot].present) absent.emplace_back(slot, files_[slot].path);
  }
  std::vector<std::tuple<std::size_t, std::filesystem::file_time_type, std::uintmax_t>> seen;
  for (const auto& [slot, path] : absent) {
    std::error_code error;
    const auto modified = std::filesystem::last_write_time(path, error);
    const auto size = error ? 0 : std::filesystem::file_size(path, error);
    if (!error && size) seen.emplace_back(slot, modified, size);
  }
  std::size_t beyond{};
  const auto last = std::int64_t(s.start_frame) + std::int64_t(spec_.slots - 1) * s.frame_step;
  std::error_code error;
  for (std::filesystem::directory_iterator entry(spec_.directory, error), end; !error && entry != end; entry.increment(error)) {
    const auto name = entry->path().filename().u8string();
    const std::string text(name.begin(), name.end());
    if (text.size() <= s.prefix.size() + s.suffix.size() || !text.starts_with(s.prefix) || !text.ends_with(s.suffix)) continue;
    const auto digits = std::string_view(text).substr(s.prefix.size(), text.size() - s.prefix.size() - s.suffix.size());
    if (digits.size() > 9 || !std::ranges::all_of(digits, [](unsigned char c) { return std::isdigit(c) != 0; })) continue;
    const auto frame = std::stoll(std::string(digits));
    if (frame > last && (frame - s.start_frame) % s.frame_step == 0) ++beyond;
  }
  std::lock_guard lock(mutex_);
  bool arrived = false;
  for (const auto& [slot, modified, size] : seen) {
    auto& file = files_[slot];
    const std::pair stamp{modified, size};
    if (file.present || (file.rejected && *file.rejected == stamp)) continue;
    if (file.arriving != stamp) {
      file.arriving = stamp;
      continue;
    }
    file.present = true;
    file.modified = modified;
    file.size = size;
    file.rejected.reset();
    file.arriving.reset();
    arrived = true;
  }
  if (arrived) {
    attempted_.reset();
    ++content_revision_;
  }
  if (arrived || beyond != beyond_) ++revision_;
  beyond_ = beyond;
}

void ImageSequenceStore::run(std::stop_token stop) {
  auto next_watch = std::chrono::steady_clock::now() + kWatchInterval;
  while (!stop.stop_requested()) {
    std::unique_lock lock(mutex_);
    // Stop with Error names its frames up front, so nothing arrives to watch for.
    const bool watching = spec_.sequence.missing != core::ImageSequenceMissing::error;
    const auto requested = [this] { return requested_.has_value(); };
    if (watching) {
      wake_.wait_until(lock, stop, next_watch, requested);
    } else {
      wake_.wait(lock, stop, requested);
    }
    if (stop.stop_requested()) return;
    if (watching && std::chrono::steady_clock::now() >= next_watch) {
      lock.unlock();
      watch();
      next_watch = std::chrono::steady_clock::now() + kWatchInterval;
      lock.lock();
    }
    if (!requested_) continue;
    const auto file = *requested_;
    requested_.reset();
    attempted_ = std::pair{file, live_version_};
    const auto wanted = wanted_locked(file);
    if (wanted.empty()) continue;  // A lane is reading them; its publication serves this request.
    auto& reading = in_flight_[file];
    reading.insert(wanted.begin(), wanted.end());
    const auto content_revision = content_revision_.load();
    lock.unlock();
    std::vector<std::pair<SequencePass, Pixels>> decoded;
    std::string failure;
    try {
      decoded = decode_passes(file, wanted, false, stop);
    } catch (const std::exception& error) {
      failure = error.what();
    }
    lock.lock();
    auto& flight = in_flight_[file];
    for (const auto& value : wanted) flight.erase(value);
    if (flight.empty()) in_flight_.erase(file);
    if (stop.stop_requested()) return;
    if (content_revision != content_revision_.load()) {
      attempted_.reset();
      if (!requested_) requested_ = file;
      decoded_.notify_all();
      ++revision_;
      continue;
    }
    if (!failure.empty() && spec_.sequence.missing != core::ImageSequenceMissing::error) {
      reject_locked(file);
      error_.clear();
    } else {
      error_ = failure;
    }
    if (failure.empty()) {
      publish_locked(file, std::move(decoded));
      if (const auto frame = resident_locked(file)) displayed_ = frame;
      attempted_.reset();
    }
    decoded_.notify_all();
    ++revision_;
  }
}

}  // namespace vecto::application
