#include "recording_input_io.hpp"
#include "recording_x11_guard.hpp"
#include <X11/Xlib.h>
#include <X11/Xproto.h>
#include <X11/extensions/recordconst.h>
#include <dlfcn.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <algorithm>
#include <cstring>
#include <future>
#include <mutex>
#include <thread>

namespace vecto::application {
namespace {
// XRecord's public C ABI. Load the deployed XTest runtime, as the capture
// adapter does for XComposite; no input is grabbed, suppressed or injected.
struct Range8 { unsigned char first{}, last{}; };
struct Range16 { unsigned short first{}, last{}; };
struct ExtRange { Range8 major; Range16 minor; };
struct RecordRange {
  Range8 requests, replies; ExtRange ext_requests, ext_replies;
  Range8 delivered, device, errors; Bool started{}, died{};
};
struct RecordData {
  XID id_base; Time server_time; unsigned long sequence; int category;
  Bool swapped; unsigned char* data; unsigned long length;
};
using Clock = std::chrono::steady_clock;
class Input final : public NativeRecordingInput {
 public:
  Input(CaptureTarget target, const std::filesystem::path& path, const core::Uuid& take, Clock::time_point origin)
      : target_(std::move(target)), origin_(origin), output_(path, std::ios::binary) {
    std::array<char, input_header_size> header{};
    std::copy_n("VECTOIN2", 8, header.data()); std::copy(take.text().begin(), take.text().end(), header.data()+8);
    output_.write(header.data(), header.size());
    if (!output_) throw std::runtime_error("Cannot create recording input metadata");
    std::promise<void> ready; auto started = ready.get_future();
    worker_ = std::jthread([this, ready = std::move(ready)](std::stop_token stop) mutable {
      try { run(stop, ready); }
      catch (...) {
        const auto failure = std::current_exception();
        { std::lock_guard lock(mutex_); failure_ = failure; }
        try { ready.set_exception(failure); } catch (...) {}
      }
    });
    started.get();
  }
  void check() override { std::lock_guard lock(mutex_); if (failure_) std::rethrow_exception(failure_); }
  std::uint64_t finish() override {
    worker_.request_stop(); if (worker_.joinable()) worker_.join(); check();
    output_.flush(); if (!output_) throw std::runtime_error("Cannot finalize recording input metadata");
    output_.close(); return count_;
  }
 private:
  template<class T> T function(const char* name) {
    auto value = reinterpret_cast<T>(dlsym(library_.get(), name));
    if (!value) throw std::runtime_error("XRecord input capture runtime is unavailable");
    return value;
  }
  void run(std::stop_token stop, std::promise<void>& ready) {
    library_.reset(dlopen("libXtst.so.6", RTLD_NOW | RTLD_LOCAL));
    if (!library_) throw std::runtime_error("Raw pointer capture requires the XRecord runtime (libXtst)");
    std::unique_ptr<Display, int(*)(Display*)> control(XOpenDisplay(nullptr), XCloseDisplay);
    std::unique_ptr<Display, int(*)(Display*)> data(XOpenDisplay(nullptr), XCloseDisplay);
    if (!control || !data) throw std::runtime_error("Cannot open native recording input connection");
    display_ = control.get();
    int major{}, minor{};
    if (!function<Status(*)(Display*, int*, int*)>("XRecordQueryVersion")(display_, &major, &minor))
      throw std::runtime_error("This X11 server does not support passive XRecord input capture");
    free_data_ = function<void(*)(RecordData*)>("XRecordFreeData");
    auto range = RecordRange{}; range.device = {ButtonPress, MotionNotify};
    RecordRange* ranges[] = {&range}; unsigned long clients[] = {XRecordAllClients};
    const auto context = function<XID(*)(Display*, int, unsigned long*, int, RecordRange**, int)>(
        "XRecordCreateContext")(display_, 0, clients, 1, ranges, 1);
    if (!context) throw std::runtime_error("Cannot create native input recording context");
    XSync(display_, False);
    const auto release = [this, context](Display* d) {
      Guard guard(d);
      function<Status(*)(Display*, XID)>("XRecordDisableContext")(d, context);
      function<Status(*)(Display*, XID)>("XRecordFreeContext")(d, context); XSync(d, False);
    };
    std::unique_ptr<Display, decltype(release)> cleanup(display_, release);
    if (!function<Status(*)(Display*, XID, void(*)(XPointer, RecordData*), XPointer)>(
        "XRecordEnableContextAsync")(data.get(), context, callback, reinterpret_cast<XPointer>(this)))
      throw std::runtime_error("Cannot start native input recording");
    // EnableContextAsync delivers StartOfData before returning. Its server clock
    // anchors native event times to the same steady-clock origin as video PTS.
    if (!anchored_) throw std::runtime_error("The input clock could not be synchronized");
    update_mapping(); pointer_boundary(); ready.set_value();
    auto process = function<void(*)(Display*)>("XRecordProcessReplies");
    while (!stop.stop_requested()) {
      pollfd fd{ConnectionNumber(data.get()), POLLIN, 0};
      if (poll(&fd, 1, 4) < 0 || (fd.revents & (POLLERR | POLLHUP | POLLNVAL)))
        throw std::runtime_error("Native input stream disconnected; recording is incomplete");
      if (fd.revents & POLLIN) {
        int queued{};
        if (ioctl(fd.fd, FIONREAD, &queued) || queued > 4*1024*1024)
          throw std::runtime_error("Native input queue exceeded its budget; recording is incomplete");
        process(data.get());
      }
      check();
      if (update_mapping()) pointer_boundary();
    }
    // Close the stream with an explicit boundary, including the final button mask.
    pointer_boundary(true);
  }
  static void callback(XPointer closure, RecordData* data) noexcept {
    auto& self = *reinterpret_cast<Input*>(closure);
    try {
      if (data->category == XRecordStartOfData) {
        self.anchor_time_ = Clock::now(); self.anchor_server_ = std::uint32_t(data->server_time); self.anchored_ = true;
      } else if (data->category == XRecordFromServer && !data->swapped) {
        for (unsigned long offset = 0; offset + 32 <= data->length * 4; offset += 32) {
          xEvent event{}; std::memcpy(&event, data->data + offset, 32);
          const auto type = event.u.u.type & 127;
          if (type < ButtonPress || type > MotionNotify) continue;
          const auto& e = event.u.keyButtonPointer;
          const auto time = self.anchor_time_ + std::chrono::milliseconds(std::int32_t(e.time - self.anchor_server_));
          if (time < self.origin_) continue;
          auto sample = self.position(e.rootX, e.rootY, time);
          sample.native_milliseconds = e.time;
          sample.kind = type == ButtonPress ? core::RecordingInputKind::press :
              type == ButtonRelease ? core::RecordingInputKind::release : core::RecordingInputKind::pointer;
          sample.button = type == MotionNotify ? 0 : event.u.u.detail;
          if (sample.button && sample.button <= 32) {
            const auto bit = 1u << (sample.button-1);
            if (type == ButtonPress) self.buttons_ |= bit; else self.buttons_ &= ~bit;
          }
          sample.buttons = self.buttons_; self.append(sample);
        }
      }
    } catch (...) { std::lock_guard lock(self.mutex_); self.failure_ = std::current_exception(); }
    self.free_data_(data);
  }
  bool update_mapping() {
    Guard guard(display_);
    auto next = target_.area;
    if (target_.window) {
      XWindowAttributes attributes{}; Window child{};
      if (!XGetWindowAttributes(display_, target_.window, &attributes) || attributes.map_state != IsViewable ||
          !XTranslateCoordinates(display_, target_.window, DefaultRootWindow(display_), 0, 0, &next.x, &next.y, &child))
        throw std::runtime_error("Recording input target is unavailable");
      if (attributes.width != next.width || attributes.height != next.height)
        throw std::runtime_error("Recording input target resized");
    }
    const bool changed = !revision_ || next.x != area_.x || next.y != area_.y;
    if (changed) { area_ = next; ++revision_; mapping_time_ = Clock::now(); }
    excluded_.clear();
    for (const auto window : target_.excluded_windows) {
      XWindowAttributes a{}; CaptureArea bounds; Window child{};
      if (XGetWindowAttributes(display_, window, &a) && a.map_state == IsViewable &&
          XTranslateCoordinates(display_, window, DefaultRootWindow(display_), 0, 0, &bounds.x, &bounds.y, &child)) {
        bounds.width = a.width; bounds.height = a.height; excluded_.push_back(bounds);
      }
    }
    if (!guard.ok()) throw std::runtime_error("Native input target changed; recording is incomplete");
    return changed;
  }
  core::RecordingInput position(int x, int y, Clock::time_point time) {
    core::RecordingInput v;
    v.microseconds = std::max<std::int64_t>(0, std::chrono::duration_cast<std::chrono::microseconds>(time-origin_).count());
    v.x = x; v.y = y; v.origin_x = area_.x; v.origin_y = area_.y;
    v.width = area_.width; v.height = area_.height; v.mapping_revision = revision_;
    v.status = x >= area_.x && y >= area_.y && x < area_.x+area_.width && y < area_.y+area_.height
        ? core::RecordingInputStatus::captured : core::RecordingInputStatus::outside;
    if (time < mapping_time_) v.status = core::RecordingInputStatus::unknown;
    for (const auto& a : excluded_)
      if (x >= a.x && y >= a.y && x < a.x+a.width && y < a.y+a.height) v.status = core::RecordingInputStatus::excluded;
    return v;
  }
  void pointer_boundary(bool end = false) {
    Guard guard(display_);
    Window root{}, child{}; int x{}, y{}, wx{}, wy{}; unsigned mask{};
    if (!XQueryPointer(display_, DefaultRootWindow(display_), &root, &child, &x, &y, &wx, &wy, &mask) || !guard.ok())
      throw std::runtime_error("Cannot read initial pointer position");
    auto v = position(x, y, Clock::now()); v.kind = core::RecordingInputKind::boundary;
    if (!count_) buttons_ = (mask >> 8) & 31u;
    v.buttons = buttons_;
    if (end) v.status = core::RecordingInputStatus::unknown;
    append(v);
  }
  void append(core::RecordingInput v) {
    // Native timestamps have millisecond precision. Boundary observations and
    // already queued events may tie; IDs preserve order without dropping edges.
    v.microseconds = std::max(v.microseconds, last_time_); last_time_ = v.microseconds;
    v.id = ++count_; write_input(output_, v);
  }
  CaptureTarget target_; Clock::time_point origin_, anchor_time_, mapping_time_;
  CaptureArea area_; std::uint32_t revision_{}, anchor_server_{}, buttons_{};
  std::vector<CaptureArea> excluded_;
  bool anchored_{}; std::uint64_t count_{}, last_time_{};
  std::ofstream output_; std::mutex mutex_; std::exception_ptr failure_;
  std::unique_ptr<void, int(*)(void*)> library_{nullptr, dlclose};
  Display* display_{}; void(*free_data_)(RecordData*){};
  std::jthread worker_;
};
} // namespace
std::unique_ptr<NativeRecordingInput> record_input(const CaptureTarget& target, const std::filesystem::path& path,
    const core::Uuid& take, Clock::time_point origin) { return std::make_unique<Input>(target, path, take, origin); }
} // namespace vecto::application
