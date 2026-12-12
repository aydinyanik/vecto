#include "recording_pipewire.hpp"
#include "recording_vulkan.hpp"
#include <cstdlib>
#include <sys/mman.h>
#include "recording_pipewire_api.hpp"
#include <spa/param/video/format-utils.h>
#include <spa/pod/builder.h>
#include <spa/buffer/meta.h>
#include <cmath>
#include <limits>
#include <array>
#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <mutex>
#include <stdexcept>
#include <unistd.h>

namespace vecto::application {
namespace {
class PipeWireCapture final : public NativeCapture {
 public:
  PipeWireCapture(int fd, std::uint32_t node, const std::string& serial, std::stop_token stop,
                  PortalCaptureOptions options)
      : options_(std::move(options)), stop_(stop) {
    // PipeWire initialization is process-wide and idempotent. The stream and its
    // callbacks are confined to our loop, which is joined before any state dies.
    try {
      (void)pipewire_api();
    } catch (...) {
      close(fd);
      throw;
    }
    pipewire_api().init(nullptr, nullptr);
    loop_ = pipewire_api().thread_loop_new("vecto-recording", nullptr);
    if (!loop_) {
      close(fd);
      pipewire_api().deinit();
      throw std::runtime_error("Cannot create the PipeWire capture loop");
    }
    try {
      context_ = pipewire_api().context_new(pipewire_api().thread_loop_get_loop(loop_), nullptr, 0);
      if (!context_) {
        close(fd);
        throw std::runtime_error("Cannot create the PipeWire context");
      }
      core_ = pipewire_api().context_connect_fd(context_, fd, nullptr, 0);
      if (!core_) throw std::runtime_error("Cannot connect to the portal's PipeWire remote");
      node_ = node;
      registry_ = pw_core_get_registry(core_, PW_VERSION_REGISTRY, 0);
      if (!registry_) throw std::runtime_error("Cannot inspect the authorized PipeWire source");
      node_events_.version = PW_VERSION_NODE_EVENTS;
      node_events_.info = [](void* data, const pw_node_info* info) {
        auto& self = *static_cast<PipeWireCapture*>(data);
        if (!info->props) return;
        // KWin passes its capture identity as the stream name, which PipeWire
        // stores in media.name. node.name can instead be the process name.
        if (const auto* name = spa_dict_lookup(info->props, PW_KEY_MEDIA_NAME)) {
          std::lock_guard lock(self.mutex_);
          self.source_name_ = name;
          self.changed_.notify_all();
        }
      };
      registry_events_.version = PW_VERSION_REGISTRY_EVENTS;
      registry_events_.global = [](void* data, std::uint32_t id, std::uint32_t,
                                   const char* type, std::uint32_t version, const spa_dict*) {
        auto& self = *static_cast<PipeWireCapture*>(data);
        if (id == self.node_ && std::strcmp(type, PW_TYPE_INTERFACE_Node) == 0 && !self.source_node_) {
          self.source_node_ = static_cast<pw_node*>(pw_registry_bind(self.registry_, id,
              PW_TYPE_INTERFACE_Node, std::min(version, std::uint32_t(PW_VERSION_NODE)), 0));
          if (self.source_node_)
            pw_node_add_listener(self.source_node_, &self.node_listener_, &self.node_events_, &self);
        }
      };
      pw_registry_add_listener(registry_, &registry_listener_, &registry_events_, this);
      const spa_dict_item property_items[] = {
          SPA_DICT_ITEM_INIT(PW_KEY_MEDIA_TYPE, "Video"),
          SPA_DICT_ITEM_INIT(PW_KEY_MEDIA_CATEGORY, "Capture"),
          SPA_DICT_ITEM_INIT(PW_KEY_MEDIA_ROLE, "Screen"),
      };
      const spa_dict property_dict = SPA_DICT_INIT_ARRAY(property_items);
      auto* properties = pipewire_api().properties_new_dict(&property_dict);
      if (!serial.empty()) pipewire_api().properties_set(properties, PW_KEY_TARGET_OBJECT, serial.c_str());
      stream_ = pipewire_api().stream_new(core_, "Vecto Screen Recording", properties);
      if (!stream_) throw std::runtime_error("Cannot create the PipeWire capture stream");
      events_.version = PW_VERSION_STREAM_EVENTS;
      events_.state_changed = state_changed;
      events_.param_changed = param_changed;
      events_.process = process;
      pipewire_api().stream_add_listener(stream_, &listener_, &events_, this);
      serial_ = serial;
      if (const auto* forced = std::getenv("VECTO_RECORDING_FORCE_CPU"); forced && std::strcmp(forced, "1") == 0) {
        fallback_reason_ = "CPU capture forced by VECTO_RECORDING_FORCE_CPU=1";
      } else {
        try {
          gpu_ = std::make_unique<RecordingVulkan>();
        } catch (const std::exception& error) {
          fallback_reason_ = error.what();
        }
      }
      connect_stream();
      if (pipewire_api().thread_loop_start(loop_) < 0)
        throw std::runtime_error("Cannot start the PipeWire capture loop");
      started_ = true;
    } catch (...) {
      release();
      throw;
    }
  }

  ~PipeWireCapture() override { release(); }

  CaptureFrame grab() override {
    CaptureFrame frame;
    grab_into(frame);
    return frame;
  }

  void grab_into(CaptureFrame& frame) override {
    std::unique_lock lock(mutex_);
    const auto ready = [this, &frame] {
      return !error_.empty() || fallback_requested_ || pending_ || !frame.bgra.empty() || frame.gpu;
    };
    if (!ready()) {
      if (!changed_.wait_for(lock, stop_, std::chrono::seconds(10), ready))
        throw std::runtime_error(stop_.stop_requested() ? "Recording cancelled" : "No video frames from the desktop portal");
    }
    if (fallback_requested_) {
      const auto reason = fallback_reason_;
      lock.unlock();
      if (!use_cpu(reason)) throw std::runtime_error(reason);
      frame = {};
      grab_into(frame);
      return;
    }
    if (!error_.empty()) throw std::runtime_error(error_);
    if (pending_) {
      std::swap(frame, latest_);
      pending_ = false;
    }
  }

  void begin_input(const std::filesystem::path& path, const core::Uuid& take,
                   std::chrono::steady_clock::time_point origin) override {
    if (options_.input) options_.input->begin(path, take, origin);
  }
  void drain_input() override {
    if (options_.input) options_.input->drain();
  }
  std::uint64_t finish_input() override {
    return options_.input ? options_.input->finish() : 0;
  }
  void describe(RecordingResult& result) override {
    std::lock_guard lock(mutex_);
    result.source_type = options_.source_type;
    result.logical_source = options_.logical_source;
    result.pixel_region = pixel_region_;
    result.stream_width = stream_width_;
    result.stream_height = stream_height_;
    result.frame_transport = dmabuf_ ? "dmabuf" : "shm";
    result.fallback_reason = fallback_reason_;
  }
  bool portal_input() const override { return true; }
  std::string source_name() override {
    std::unique_lock lock(mutex_);
    const auto ready = [this] { return !source_name_.empty() || !error_.empty(); };
    if (!changed_.wait_for(lock, stop_, std::chrono::seconds(5), ready))
      throw std::runtime_error("The authorized PipeWire source did not expose its capture identity");
    if (!error_.empty()) throw std::runtime_error(error_);
    return source_name_;
  }
  bool use_cpu(const std::string& reason) override {
    pipewire_api().thread_loop_lock(loop_);
    if (!gpu_) {
      pipewire_api().thread_loop_unlock(loop_);
      return false;
    }
    try {
      pipewire_api().stream_disconnect(stream_);
      gpu_.reset();
      {
        std::lock_guard lock(mutex_);
        latest_ = {};
        pending_ = false;
        dmabuf_ = false;
        fallback_requested_ = false;
        fallback_reason_ = reason;
        error_.clear();
      }
      connect_stream();
    } catch (...) {
      pipewire_api().thread_loop_unlock(loop_);
      throw;
    }
    pipewire_api().thread_loop_unlock(loop_);
    return true;
  }
  void refresh_after(std::chrono::steady_clock::time_point time) override {
    std::unique_lock lock(mutex_);
    const auto ready = [this, time] { return !error_.empty() || (pending_ && latest_.captured_at >= time); };
    if (!changed_.wait_for(lock, stop_, std::chrono::seconds(5), ready))
      throw std::runtime_error("No fresh frame after changing the shared window");
    if (!error_.empty()) throw std::runtime_error(error_);
  }

 private:
  void connect_stream() {
    std::array<std::uint8_t, 16384> storage{};
    spa_pod_builder builder{};
    spa_pod_builder_init(&builder, storage.data(), storage.size());
    std::vector<const spa_pod*> params;
    const spa_rectangle minimum{1, 1}, maximum{4096, 2160}, preferred{1920, 1080};
    const spa_fraction rate{options_.fps, 1}, minimum_rate{0, 1}, maximum_rate{60, 1};
    if (gpu_) {
      for (const auto& format : gpu_->formats()) {
        spa_pod_frame object{}, choice{};
        spa_pod_builder_push_object(&builder, &object, SPA_TYPE_OBJECT_Format, SPA_PARAM_EnumFormat);
        spa_pod_builder_add(&builder,
            SPA_FORMAT_mediaType, SPA_POD_Id(SPA_MEDIA_TYPE_video),
            SPA_FORMAT_mediaSubtype, SPA_POD_Id(SPA_MEDIA_SUBTYPE_raw),
            SPA_FORMAT_VIDEO_format, SPA_POD_Id(format.spa_format),
            SPA_FORMAT_VIDEO_size, SPA_POD_CHOICE_RANGE_Rectangle(&preferred, &minimum, &maximum),
            SPA_FORMAT_VIDEO_framerate, SPA_POD_CHOICE_RANGE_Fraction(&rate, &minimum_rate, &maximum_rate), 0);
        spa_pod_builder_prop(&builder, SPA_FORMAT_VIDEO_modifier,
            SPA_POD_PROP_FLAG_MANDATORY | SPA_POD_PROP_FLAG_DONT_FIXATE);
        spa_pod_builder_push_choice(&builder, &choice, SPA_CHOICE_Enum, 0);
        spa_pod_builder_long(&builder, std::int64_t(format.modifiers.front()));
        for (const auto modifier : format.modifiers) spa_pod_builder_long(&builder, std::int64_t(modifier));
        spa_pod_builder_pop(&builder, &choice);
        params.push_back(static_cast<const spa_pod*>(spa_pod_builder_pop(&builder, &object)));
      }
    }
    params.push_back(static_cast<const spa_pod*>(spa_pod_builder_add_object(&builder,
        SPA_TYPE_OBJECT_Format, SPA_PARAM_EnumFormat,
        SPA_FORMAT_mediaType, SPA_POD_Id(SPA_MEDIA_TYPE_video),
        SPA_FORMAT_mediaSubtype, SPA_POD_Id(SPA_MEDIA_SUBTYPE_raw),
        SPA_FORMAT_VIDEO_format, SPA_POD_CHOICE_ENUM_Id(7, SPA_VIDEO_FORMAT_BGRA,
            SPA_VIDEO_FORMAT_BGRA, SPA_VIDEO_FORMAT_BGRx, SPA_VIDEO_FORMAT_RGBA, SPA_VIDEO_FORMAT_RGBx,
            SPA_VIDEO_FORMAT_RGB, SPA_VIDEO_FORMAT_BGR),
        SPA_FORMAT_VIDEO_size, SPA_POD_CHOICE_RANGE_Rectangle(&preferred, &minimum, &maximum),
        SPA_FORMAT_VIDEO_framerate, SPA_POD_CHOICE_RANGE_Fraction(&rate, &minimum_rate, &maximum_rate))));
    // Never ask PipeWire to map buffers: even a DMA-BUF marked MAPPABLE must
    // stay off the CPU. Only the explicitly selected MemFd path maps below.
    if (pipewire_api().stream_connect(stream_, PW_DIRECTION_INPUT, serial_.empty() ? node_ : PW_ID_ANY,
        PW_STREAM_FLAG_AUTOCONNECT, params.data(), unsigned(params.size())) < 0) {
      throw std::runtime_error("Cannot negotiate the PipeWire capture stream");
    }
  }
  void request_fallback(const std::string& reason) {
    std::lock_guard lock(mutex_);
    fallback_reason_ = reason;
    fallback_requested_ = true;
    changed_.notify_all();
  }
  void release() noexcept {
    if (started_) pipewire_api().thread_loop_stop(loop_);
    if (stream_) pipewire_api().stream_destroy(stream_);
    if (source_node_) pipewire_api().proxy_destroy(reinterpret_cast<pw_proxy*>(source_node_));
    if (registry_) pipewire_api().proxy_destroy(reinterpret_cast<pw_proxy*>(registry_));
    if (core_) pipewire_api().core_disconnect(core_);
    if (context_) pipewire_api().context_destroy(context_);
    if (loop_) pipewire_api().thread_loop_destroy(loop_);
    pipewire_api().deinit();
  }

  void fail(const char* message) {
    std::lock_guard lock(mutex_);
    error_ = message;
    changed_.notify_all();
  }

  static void state_changed(void* data, pw_stream_state, pw_stream_state state, const char* error) {
    if (state == PW_STREAM_STATE_ERROR) {
      auto& self = *static_cast<PipeWireCapture*>(data);
      if (self.gpu_) self.request_fallback(error ? error : "DMA-BUF negotiation failed");
      else self.fail(error ? error : "PipeWire capture failed");
    }
  }

  static void param_changed(void* data, std::uint32_t id, const spa_pod* param) {
    auto& self = *static_cast<PipeWireCapture*>(data);
    if (id != SPA_PARAM_Format || !param) return;
    if (spa_format_video_raw_parse(param, &self.format_) < 0 ||
        !self.format_.size.width || !self.format_.size.height ||
        self.format_.size.width > 4096 || self.format_.size.height > 2160 ||
        (self.format_.format != SPA_VIDEO_FORMAT_BGRA && self.format_.format != SPA_VIDEO_FORMAT_BGRx &&
         self.format_.format != SPA_VIDEO_FORMAT_RGBA && self.format_.format != SPA_VIDEO_FORMAT_RGBx &&
         self.format_.format != SPA_VIDEO_FORMAT_RGB && self.format_.format != SPA_VIDEO_FORMAT_BGR)) {
      self.fail("Portal recording size must be within 4096 × 2160 pixels");
      return;
    }
    const bool dmabuf = (self.format_.flags & SPA_VIDEO_FLAG_MODIFIER) != 0;
    // The producer must test allocation and return one fixed modifier before
    // either side allocates buffers for the negotiated image layout.
    if (self.format_.flags & SPA_VIDEO_FLAG_MODIFIER_FIXATION_REQUIRED) return;
    unsigned planes = 1;
    try {
      if (dmabuf) {
        if (!self.gpu_) throw std::runtime_error("Portal selected DMA-BUF without GPU import support");
        planes = self.gpu_->planes(self.format_.format, self.format_.modifier);
        self.gpu_->configure(self.format_.format, self.format_.modifier,
            self.format_.size.width, self.format_.size.height,
            portal_pixel_region(self.options_, self.format_.size.width, self.format_.size.height));
      }
      std::lock_guard lock(self.mutex_);
      self.dmabuf_ = dmabuf;
      self.latest_ = {};
      self.pending_ = false;
      if (!dmabuf && self.fallback_reason_.empty())
        self.fallback_reason_ = "Portal negotiated shared memory instead of DMA-BUF";
    } catch (const std::exception& error) {
      self.request_fallback(error.what());
      return;
    }
    // Explicit sync is an optional second buffer layout. Both keep the image
    // planes as DMA-BUF; timeline FDs are control handles, never pixel memory.
    std::array<std::uint8_t, 1024> storage{};
    spa_pod_builder builder{};
    spa_pod_builder_init(&builder, storage.data(), storage.size());
    std::vector<const spa_pod*> params;
    if (dmabuf && self.gpu_->explicit_sync()) {
      params.push_back(static_cast<const spa_pod*>(spa_pod_builder_add_object(&builder,
          SPA_TYPE_OBJECT_ParamBuffers, SPA_PARAM_Buffers,
          SPA_PARAM_BUFFERS_buffers, SPA_POD_CHOICE_RANGE_Int(4, 2, 8),
          SPA_PARAM_BUFFERS_blocks, SPA_POD_Int(planes + 2),
          SPA_PARAM_BUFFERS_dataType, SPA_POD_CHOICE_FLAGS_Int((1 << SPA_DATA_DmaBuf) | (1 << SPA_DATA_SyncObj)),
          SPA_PARAM_BUFFERS_metaType, SPA_POD_Int(1 << SPA_META_SyncTimeline))));
      params.push_back(static_cast<const spa_pod*>(spa_pod_builder_add_object(&builder,
          SPA_TYPE_OBJECT_ParamMeta, SPA_PARAM_Meta,
          SPA_PARAM_META_type, SPA_POD_Id(SPA_META_SyncTimeline),
          SPA_PARAM_META_size, SPA_POD_Int(sizeof(spa_meta_sync_timeline)))));
    }
    params.push_back(static_cast<const spa_pod*>(spa_pod_builder_add_object(&builder,
        SPA_TYPE_OBJECT_ParamBuffers, SPA_PARAM_Buffers,
        SPA_PARAM_BUFFERS_buffers, SPA_POD_CHOICE_RANGE_Int(4, 2, 8),
        SPA_PARAM_BUFFERS_blocks, SPA_POD_Int(planes),
        SPA_PARAM_BUFFERS_dataType, SPA_POD_CHOICE_FLAGS_Int(dmabuf ? (1 << SPA_DATA_DmaBuf) :
            (1 << SPA_DATA_MemPtr) | (1 << SPA_DATA_MemFd)))));
    params.push_back(
        static_cast<const spa_pod*>(spa_pod_builder_add_object(&builder,
            SPA_TYPE_OBJECT_ParamMeta, SPA_PARAM_Meta,
            SPA_PARAM_META_type, SPA_POD_Id(SPA_META_Header),
            SPA_PARAM_META_size, SPA_POD_Int(sizeof(spa_meta_header)))));
    if (self.options_.metadata_cursor) params.push_back(static_cast<const spa_pod*>(spa_pod_builder_add_object(&builder,
            SPA_TYPE_OBJECT_ParamMeta, SPA_PARAM_Meta,
            SPA_PARAM_META_type, SPA_POD_Id(SPA_META_Cursor),
            SPA_PARAM_META_size, SPA_POD_CHOICE_RANGE_Int(
                sizeof(spa_meta_cursor) + sizeof(spa_meta_bitmap) + 256 * 256 * 4,
                sizeof(spa_meta_cursor) + sizeof(spa_meta_bitmap),
                sizeof(spa_meta_cursor) + sizeof(spa_meta_bitmap) + 1024 * 1024 * 4))));
    pipewire_api().stream_update_params(self.stream_, params.data(), unsigned(params.size()));
  }

  static void process(void* data) noexcept {
    auto& self = *static_cast<PipeWireCapture*>(data);
    auto* buffer = pipewire_api().stream_dequeue_buffer(self.stream_);
    if (!buffer) return;
    try {
      self.consume(*buffer->buffer);
    } catch (const std::exception& error) {
      if (self.gpu_ && self.dmabuf_) self.request_fallback(error.what());
      else self.fail(error.what());
    }
    pipewire_api().stream_queue_buffer(self.stream_, buffer);
  }

  void consume(const spa_buffer& buffer) {
    // Video and metadata use the same monotonic acquisition clock. In particular,
    // cursor-only buffers must be processed before checking the video chunk.
    const auto received = std::chrono::steady_clock::now();
    const auto crop = portal_pixel_region(options_, format_.size.width, format_.size.height);
    if (options_.input) options_.input->mapping(crop);
    if (options_.metadata_cursor && options_.input) {
      const auto* meta = spa_buffer_find_meta(&buffer, SPA_META_Cursor);
      if (!meta || !meta->data || meta->size < sizeof(spa_meta_cursor))
        throw std::runtime_error("The portal stream did not provide negotiated cursor metadata");
      {
        const auto* cursor = static_cast<const spa_meta_cursor*>(meta->data);
        std::vector<std::uint8_t> shape;
        if (cursor->id && cursor->bitmap_offset) {
          const auto offset = cursor->bitmap_offset;
          if (offset < sizeof(spa_meta_cursor) || offset > meta->size ||
              sizeof(spa_meta_bitmap) > meta->size - offset)
            throw std::runtime_error("Invalid PipeWire cursor bitmap offset");
          const auto* bitmap = reinterpret_cast<const spa_meta_bitmap*>(
              static_cast<const std::uint8_t*>(meta->data) + offset);
          if (bitmap->format) {
            const auto bytes = std::uint64_t(bitmap->size.height) * std::max(0, bitmap->stride);
            if (bitmap->size.width > 1024 || bitmap->size.height > 1024 ||
                bitmap->stride < static_cast<std::int64_t>(bitmap->size.width) * 4 ||
                (bitmap->offset && (bitmap->offset < sizeof(spa_meta_bitmap) ||
                 bitmap->offset > meta->size - offset || bytes > meta->size - offset - bitmap->offset)))
              throw std::runtime_error("Invalid PipeWire cursor bitmap layout");
            const auto length = offset + (bitmap->offset ? bitmap->offset + bytes : sizeof(spa_meta_bitmap));
            const auto* first = static_cast<const std::uint8_t*>(meta->data);
            shape.assign(first, first + length);
          }
        }
        options_.input->pointer(received, cursor->position.x, cursor->position.y, crop,
            cursor->id != 0 && cursor->position.x != std::numeric_limits<int>::min() &&
            cursor->position.y != std::numeric_limits<int>::min(), std::move(shape));
      }
    }
    if (!buffer.n_datas || !buffer.datas[0].chunk) return;
    const auto& plane = buffer.datas[0];
    const auto& chunk = *plane.chunk;
    if (!chunk.size || (chunk.flags & SPA_CHUNK_FLAG_CORRUPTED)) return;
    const auto width = format_.size.width;
    const auto height = format_.size.height;
    if (!width || !height) return;
    if (plane.type == SPA_DATA_DmaBuf) {
      if (!gpu_ || !dmabuf_) throw std::runtime_error("Unnegotiated DMA-BUF capture frame");
      auto converted = gpu_->convert(buffer);
      if (!converted) return;
      std::lock_guard lock(mutex_);
      stream_width_ = width;
      stream_height_ = height;
      pixel_region_ = crop;
      latest_ = {};
      latest_.width = unsigned(crop.width);
      latest_.height = unsigned(crop.height);
      latest_.captured_at = received;
      latest_.gpu = std::move(converted);
      pending_ = true;
      changed_.notify_all();
      return;
    }
    if (dmabuf_) throw std::runtime_error("Portal changed DMA-BUF transport without renegotiation");
    struct Mapping final {
      void* data{MAP_FAILED};
      std::size_t size{};
      ~Mapping() { if (data != MAP_FAILED) munmap(data, size); }
    } mapping;
    const void* data = plane.data;
    if (plane.type == SPA_DATA_MemFd && !data) {
      mapping.size = plane.maxsize;
      mapping.data = mmap(nullptr, mapping.size, PROT_READ, MAP_SHARED, int(plane.fd), plane.mapoffset);
      if (mapping.data == MAP_FAILED) throw std::runtime_error("Cannot map shared-memory capture frame");
      data = mapping.data;
    }
    if ((plane.type != SPA_DATA_MemFd && plane.type != SPA_DATA_MemPtr) || !data)
      throw std::runtime_error("Invalid shared-memory capture transport");
    const auto stride = chunk.stride;
    const bool packed_rgb = format_.format == SPA_VIDEO_FORMAT_RGB || format_.format == SPA_VIDEO_FORMAT_BGR;
    const auto row_bytes = std::size_t(width) * (packed_rgb ? 3 : 4);
    const auto output_row_bytes = std::size_t(crop.width) * 4;
    if (stride < static_cast<std::int64_t>(row_bytes) || chunk.offset > plane.maxsize ||
        std::size_t(stride) * (height - 1) + row_bytes > plane.maxsize - chunk.offset ||
        std::size_t(stride) * (height - 1) + row_bytes > chunk.size)
      throw std::runtime_error("Invalid PipeWire video buffer layout");
    const auto* source = static_cast<const std::uint8_t*>(data) + chunk.offset;
    const bool swap = format_.format == SPA_VIDEO_FORMAT_RGBA || format_.format == SPA_VIDEO_FORMAT_RGBx ||
        format_.format == SPA_VIDEO_FORMAT_RGB;
    std::lock_guard lock(mutex_);
    stream_width_ = width;
    stream_height_ = height;
    pixel_region_ = crop;
    latest_.width = static_cast<unsigned>(crop.width);
    latest_.height = static_cast<unsigned>(crop.height);
    latest_.captured_at = received;
    latest_.gpu.reset();
    latest_.bgra.resize(output_row_bytes * crop.height);
    for (int y = 0; y < crop.height; ++y) {
      auto* dest = latest_.bgra.data() + y * output_row_bytes;
      const auto* row = source + (y + crop.y) * std::size_t(stride) + crop.x * (packed_rgb ? 3 : 4);
      if (!packed_rgb) std::memcpy(dest, row, output_row_bytes);
      for (int x = 0; x < crop.width; ++x) {
        if (packed_rgb) {
          dest[4*x] = row[3*x + (swap ? 2 : 0)];
          dest[4*x+1] = row[3*x+1];
          dest[4*x+2] = row[3*x + (swap ? 0 : 2)];
        } else if (swap) {
          std::swap(dest[4*x], dest[4*x+2]);
        }
        dest[4*x+3] = 255;
      }
    }
    pending_ = true;
    changed_.notify_all();
  }

  pw_registry* registry_{};
  pw_node* source_node_{};
  pw_node_events node_events_{};
  spa_hook node_listener_{};
  pw_registry_events registry_events_{};
  spa_hook registry_listener_{};
  std::uint32_t node_{};
  std::string source_name_, serial_, fallback_reason_;
  std::unique_ptr<RecordingVulkan> gpu_;
  bool dmabuf_{}, fallback_requested_{};
  PortalCaptureOptions options_;
  bool pending_{};
  unsigned stream_width_{}, stream_height_{};
  CaptureArea pixel_region_;
  std::stop_token stop_;
  pw_thread_loop* loop_{};
  pw_context* context_{};
  pw_core* core_{};
  pw_stream* stream_{};
  spa_hook listener_{};
  pw_stream_events events_{};
  spa_video_info_raw format_{};
  bool started_{};
  std::mutex mutex_;
  std::condition_variable_any changed_;
  CaptureFrame latest_;
  std::string error_;
};
}

CaptureArea portal_pixel_region(const PortalCaptureOptions& options, unsigned width, unsigned height) {
  if (!width || !height) throw std::runtime_error("Missing PipeWire stream dimensions");
  if (!options.logical_region) return {0, 0, int(width), int(height)};
  const auto source = options.logical_source;
  const auto region = *options.logical_region;
  if (options.source_type != 1 || source.width <= 0 || source.height <= 0)
    throw std::runtime_error("Region capture requires a monitor with portal logical position and size");
  const double sx = double(width) / source.width;
  const double sy = double(height) / source.height;
  const auto left = std::lround((double(region.x) - source.x) * sx);
  const auto top = std::lround((double(region.y) - source.y) * sy);
  const auto right = std::lround((double(region.x) + region.width - source.x) * sx);
  const auto bottom = std::lround((double(region.y) + region.height - source.y) * sy);
  if (region.width <= 0 || region.height <= 0 || left < 0 || top < 0 ||
      right > width || bottom > height || right <= left || bottom <= top)
    throw std::runtime_error("Recording region must lie inside the portal-selected monitor");
  return {int(left), int(top), int(right - left), int(bottom - top)};
}

std::unique_ptr<NativeCapture> open_pipewire_capture(int fd, std::uint32_t node,
    const std::string& serial, std::stop_token stop, PortalCaptureOptions options) {
  return std::make_unique<PipeWireCapture>(fd, node, serial, stop, std::move(options));
}
}
