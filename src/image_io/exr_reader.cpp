#include "exr_reader.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstring>
#include <exception>
#include <stdexcept>
#include <string_view>
#include <thread>

namespace vecto::image_io::detail {
namespace {
std::atomic<std::uint64_t> reader_opens{};
constexpr std::string_view kCryptomattePrefix = "cryptomatte/";
}  // namespace

std::uint64_t exr_reader_open_count() noexcept { return reader_opens.load(); }

ExrReader::ExrReader(std::span<const std::uint8_t> bytes) : bytes_(bytes) { open(); }
ExrReader::ExrReader(const FileSource& file) : file_(&file) { open(); }
ExrReader::~ExrReader() {
  if (context_) exr_finish(&context_);
}

void ExrReader::check(exr_result_t result, const char* what) {
  if (result == EXR_ERR_SUCCESS) return;
  std::lock_guard lock(error_mutex_);
  throw std::runtime_error(std::string("OpenEXR ") + what + " failed: " +
                           (error_.empty() ? exr_get_default_error_message(result) : error_));
}

std::int64_t ExrReader::read(void* buffer, std::uint64_t size, std::uint64_t offset) const noexcept {
  if (file_) return file_->read(buffer, size, offset);
  if (offset >= bytes_.size()) return 0;
  const auto count = std::min<std::uint64_t>(size, bytes_.size() - offset);
  std::memcpy(buffer, bytes_.data() + offset, count);
  return static_cast<std::int64_t>(count);
}

std::uint64_t ExrReader::size() const noexcept { return file_ ? file_->size() : bytes_.size(); }

void ExrReader::open() {
  std::array<std::uint8_t, 4> magic{};
  if (read(magic.data(), magic.size(), 0) != 4 || magic != std::array<std::uint8_t, 4>{0x76, 0x2f, 0x31, 1})
    throw std::runtime_error("Render passes need an OpenEXR source");
  exr_context_initializer_t init = EXR_DEFAULT_CONTEXT_INITIALIZER;
  init.user_data = this;
  init.read_fn = [](exr_const_context_t, void* user, void* buffer, std::uint64_t size, std::uint64_t offset,
                    exr_stream_error_func_ptr_t) -> std::int64_t {
    return static_cast<ExrReader*>(user)->read(buffer, size, offset);
  };
  init.size_fn = [](exr_const_context_t, void* user) -> std::int64_t {
    return static_cast<std::int64_t>(static_cast<ExrReader*>(user)->size());
  };
  init.error_handler_fn = [](exr_const_context_t context, exr_result_t, const char* message) {
    void* user{};
    if (exr_get_user_data(context, &user) == EXR_ERR_SUCCESS && user && message) {
      auto& reader = *static_cast<ExrReader*>(user);
      std::lock_guard lock(reader.error_mutex_);
      reader.error_ = message;
    }
  };
  ++reader_opens;
  check(exr_start_read(&context_, "source.exr", &init), "open");
  try {
    int count{};
    check(exr_get_count(context_, &count), "part count");
    for (int index = 0; index < count; ++index) {
      parts_.push_back(read_part(index));
    }
  } catch (...) {
    exr_finish(&context_);
    throw;
  }
}

ExrPart ExrReader::read_part(int index) {
  ExrPart part;
  check(exr_get_storage(context_, index, &part.storage), "storage");
  if (part.storage == EXR_STORAGE_DEEP_SCANLINE || part.storage == EXR_STORAGE_DEEP_TILED)
    throw std::runtime_error("Deep OpenEXR files are not supported for render passes");
  if (part.storage != EXR_STORAGE_SCANLINE && part.storage != EXR_STORAGE_TILED)
    throw std::runtime_error("OpenEXR part has no flat image");
  const exr_attribute_t* attribute{};
  if (exr_get_attribute_by_name(context_, index, "multiView", &attribute) == EXR_ERR_SUCCESS ||
      exr_get_attribute_by_name(context_, index, "view", &attribute) == EXR_ERR_SUCCESS)
    throw std::runtime_error("Multi-view (stereo) OpenEXR files are not supported for render passes");
  const char* name{};
  if (exr_get_name(context_, index, &name) == EXR_ERR_SUCCESS && name) part.name = name;
  check(exr_get_data_window(context_, index, &part.data), "data window");
  check(exr_get_display_window(context_, index, &part.display), "display window");
  if (part.data.max.x < part.data.min.x || part.data.max.y < part.data.min.y)
    throw std::runtime_error("OpenEXR part has no flat image");
  const exr_attr_chlist_t* channels{};
  check(exr_get_channels(context_, index, &channels), "channel list");
  for (int n = 0; channels && n < channels->num_channels; ++n) {
    const auto& entry = channels->entries[n];
    part.channels.push_back({entry.name.str ? entry.name.str : "", entry.pixel_type});
    // Subsampled (chroma) channels are not render passes.
    if (entry.x_sampling != 1 || entry.y_sampling != 1) part.channels.back().name.clear();
  }
  // Cryptomatte layers describe themselves in string attributes (name, hash, conversion,
  // manifest or manif_file) under cryptomatte/<key>/.
  int attributes{};
  if (exr_get_attribute_count(context_, index, &attributes) == EXR_ERR_SUCCESS)
    for (int n = 0; n < attributes; ++n) {
      const exr_attribute_t* entry{};
      if (exr_get_attribute_by_index(context_, index, EXR_ATTR_LIST_FILE_ORDER, n, &entry) != EXR_ERR_SUCCESS ||
          !entry || !entry->name || entry->type != EXR_ATTR_STRING || !entry->string)
        continue;
      const std::string_view key(entry->name);
      if (!key.starts_with(kCryptomattePrefix)) continue;
      part.cryptomatte.emplace_back(std::string(key.substr(kCryptomattePrefix.size())),
          std::string(entry->string->str ? entry->string->str : "", std::size_t(std::max(0, entry->string->length))));
    }
  return part;
}

void decode_exr_bands(ExrReader& reader, std::uint32_t index, std::span<const int> needed, int planes,
                      std::uint64_t working_bytes, std::stop_token stop, const ExrBandEmit& emit) {
  const auto& part = reader.parts()[index];
  const int width = part.data.max.x - part.data.min.x + 1, height = part.data.max.y - part.data.min.y + 1;
  // Rows decode in bands: one scanline chunk, or one row of tiles.
  const bool tiled = part.storage == EXR_STORAGE_TILED;
  std::uint32_t tile_width{}, tile_height{};
  std::int32_t tiles_x{}, tiles_y{}, band{};
  if (tiled) {
    exr_tile_level_mode_t level{};
    exr_tile_round_mode_t round{};
    reader.check(exr_get_tile_descriptor(reader.context(), int(index), &tile_width, &tile_height, &level, &round),
                 "tile descriptor");
    reader.check(exr_get_tile_counts(reader.context(), int(index), 0, 0, &tiles_x, &tiles_y), "tile counts");
    band = std::int32_t(tile_height);
  } else {
    reader.check(exr_get_scanlines_per_chunk(reader.context(), int(index), &band), "chunk size");
  }
  if (band <= 0 || (tiled && (tile_width == 0 || tiles_x <= 0 || tiles_y <= 0)))
    throw std::runtime_error("OpenEXR part has an invalid chunk layout");
  const auto plane_size = std::size_t(width) * std::size_t(band);
  // Bands decode in parallel: each worker owns a decode pipeline and its band planes
  // (OpenEXR Core contexts allow concurrent chunk reads), and bands write disjoint rows.
  // Past 32 workers the decode is memory-bound (4K, 120 channels: 217 ms at 32, 235 at 64).
  const int bands = tiled ? tiles_y : (height + band - 1) / band;
  const auto workers = std::clamp<std::size_t>(std::min(std::thread::hardware_concurrency(), 32U), 1, std::size_t(bands));
  if (std::uint64_t(plane_size) * std::uint64_t(planes) * sizeof(float) * workers > working_bytes)
    throw std::runtime_error("OpenEXR part exceeds the configured working-memory limit");
  std::atomic<int> next{};
  std::atomic<bool> failed{};
  std::exception_ptr error;
  std::mutex error_mutex;
  const auto work = [&] {
    try {
      std::vector<float> decoded(plane_size * std::size_t(planes));
      exr_decode_pipeline_t decoder = EXR_DECODE_PIPELINE_INITIALIZER;
      bool initialized{};
      struct Pipeline final {
        exr_const_context_t context; exr_decode_pipeline_t* decoder; bool* initialized;
        ~Pipeline() { if (*initialized) exr_decoding_destroy(context, decoder); }
      } pipeline{reader.context(), &decoder, &initialized};
      // Decodes one chunk into the band planes at band-relative pixel (x, y).
      const auto decode_chunk = [&](const exr_chunk_info_t& chunk, int x, int y) {
        if (!initialized) {
          reader.check(exr_decoding_initialize(reader.context(), int(index), &chunk, &decoder), "decoder");
          initialized = true;
        } else {
          reader.check(exr_decoding_update(reader.context(), int(index), &chunk, &decoder), "decoder");
        }
        for (int c = 0; c < decoder.channel_count; ++c) {
          auto& channel = decoder.channels[c];
          const int plane = std::size_t(c) < needed.size() ? needed[std::size_t(c)] : -1;
          if (plane < 0) { channel.decode_to_ptr = nullptr; continue; }
          channel.decode_to_ptr = reinterpret_cast<std::uint8_t*>(
              decoded.data() + std::size_t(plane) * plane_size + std::size_t(y) * std::size_t(width) + std::size_t(x));
          channel.user_pixel_stride = sizeof(float);
          channel.user_line_stride = std::int32_t(std::size_t(width) * sizeof(float));
          channel.user_data_type = EXR_PIXEL_FLOAT;
          channel.user_bytes_per_element = sizeof(float);
        }
        reader.check(exr_decoding_choose_default_routines(reader.context(), int(index), &decoder), "decoder setup");
        reader.check(exr_decoding_run(reader.context(), int(index), &decoder), "pixel decode");
      };
      for (int at = next++; at < bands && !failed && !stop.stop_requested(); at = next++) {
        if (tiled) {
          int rows{};
          for (int tx = 0; tx < tiles_x; ++tx) {
            exr_chunk_info_t chunk{};
            reader.check(exr_read_tile_chunk_info(reader.context(), int(index), tx, at, 0, 0, &chunk), "tile");
            decode_chunk(chunk, tx * int(tile_width), 0);
            rows = std::max(rows, chunk.height);
          }
          emit(decoded.data(), plane_size, at * int(tile_height), rows);
        } else {
          exr_chunk_info_t chunk{};
          reader.check(exr_read_scanline_chunk_info(reader.context(), int(index), part.data.min.y + at * band, &chunk),
                       "scanline chunk");
          decode_chunk(chunk, 0, 0);
          emit(decoded.data(), plane_size, chunk.start_y - part.data.min.y, chunk.height);
        }
      }
    } catch (...) {
      std::lock_guard lock(error_mutex);
      if (!error) error = std::current_exception();
      failed = true;
    }
  };
  {
    std::vector<std::jthread> threads;
    for (std::size_t n = 1; n < workers; ++n) threads.emplace_back(work);
    work();
  }
  if (error) std::rethrow_exception(error);
}

}  // namespace vecto::image_io::detail
