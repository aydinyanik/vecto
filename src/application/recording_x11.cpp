#include "vecto/application/recording.hpp"
#include "recording_x11_guard.hpp"
#include <X11/Xlib.h>
#include <X11/Xatom.h>
#include <X11/Xutil.h>
#include <X11/keysym.h>
#include <X11/extensions/Xfixes.h>
#include <dlfcn.h>
#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstring>
#include <mutex>
#include <stdexcept>
#include <thread>
#include <unistd.h>

namespace vecto::application {
namespace {
struct Connection final {
  Display* value{XOpenDisplay(nullptr)};
  Connection() { if (!value) throw std::runtime_error("Screen recording currently requires an X11 desktop"); }
  ~Connection() { XCloseDisplay(value); }
};
std::vector<unsigned long> property(Display* display, Window window, const char* name) {
  Atom type{}; int format{}; unsigned long count{}, remaining{}; unsigned char* data{};
  const int status = XGetWindowProperty(display, window, XInternAtom(display, name, False),
      0, 16384, False, AnyPropertyType, &type, &format, &count, &remaining, &data);
  std::vector<unsigned long> result;
  if (status == Success && format == 32 && data)
    result.assign(reinterpret_cast<unsigned long*>(data), reinterpret_cast<unsigned long*>(data) + count);
  if (data) XFree(data);
  return result;
}
std::string window_name(Display* display, Window window) {
  Atom type{}; int format{}; unsigned long count{}, remaining{}; unsigned char* data{};
  XGetWindowProperty(display, window, XInternAtom(display, "_NET_WM_NAME", False), 0, 1024,
      False, AnyPropertyType, &type, &format, &count, &remaining, &data);
  std::string name;
  if (data && format == 8) name.assign(reinterpret_cast<char*>(data), count);
  if (data) XFree(data);
  if (name.empty()) {
    char* fallback{};
    if (XFetchName(display, window, &fallback) && fallback) { name = fallback; XFree(fallback); }
  }
  return name;
}
CaptureArea geometry(Display* display, Window window, bool require_visible = true) {
  XWindowAttributes attributes{};
  if (!XGetWindowAttributes(display, window, &attributes) || (require_visible && attributes.map_state != IsViewable))
    throw std::runtime_error("Recording target is closed or minimized");
  int x{}, y{}; Window child{};
  XTranslateCoordinates(display, window, DefaultRootWindow(display), 0, 0, &x, &y, &child);
  return {x, y, attributes.width, attributes.height};
}
class Capture final : public NativeCapture {
 public:
  Capture(const CaptureTarget& target, bool cursor) : target_(target), cursor_(cursor) {
    Guard guard(connection_.value);
    if (target_.window) {
      composite_.reset(dlopen("libXcomposite.so.1", RTLD_NOW | RTLD_LOCAL));
      if (composite_) {
        name_pixmap_ = reinterpret_cast<NamePixmap>(dlsym(composite_.get(), "XCompositeNameWindowPixmap"));
        redirect_ = reinterpret_cast<Redirect>(dlsym(composite_.get(), "XCompositeRedirectWindow"));
      }
      if (!name_pixmap_ || !redirect_) throw std::runtime_error("Window capture requires XComposite; use a desktop region");
      // Reparenting window managers leave the client itself unredirected even under a
      // compositor, so its own pixmap cannot be named. Automatic redirection gives it
      // off-screen storage that the server still composites as usual; closing this
      // capture's connection releases it.
      redirect_(connection_.value, target_.window, kRedirectAutomatic);
      pixmap_ = name_pixmap_(connection_.value, target_.window);
      if (!guard.ok() || !pixmap_) throw std::runtime_error("Cannot capture this window; use a desktop region");
      target_.area = geometry(connection_.value, target_.window);
    }
    if (target_.area.width <= 0 || target_.area.height <= 0) throw std::runtime_error("Choose a nonempty recording area");
    if (!guard.ok()) throw std::runtime_error("Recording target is unavailable");
  }
  ~Capture() override {
    { Guard guard(connection_.value); if (pixmap_) XFreePixmap(connection_.value, pixmap_); }
  }
  CaptureFrame grab() override {
    Guard guard(connection_.value);
    auto area = target_.area;
    if (target_.window) {
      area = geometry(connection_.value, target_.window);
      if (area.width != target_.area.width || area.height != target_.area.height)
        throw std::runtime_error("Target resized during recording");
    }
    const auto drawable = target_.window ? pixmap_ : DefaultRootWindow(connection_.value);
    auto* image = XGetImage(connection_.value, drawable, target_.window ? 0 : area.x,
        target_.window ? 0 : area.y, area.width, area.height, AllPlanes, ZPixmap);
    std::unique_ptr<XImage, void(*)(XImage*)> pixels(image, [](XImage* p) { if (p) XDestroyImage(p); });
    if (!guard.ok() || !image) throw std::runtime_error("Cannot read the recording area");
    // Pixmap XImages have no associated visual, so Xlib leaves their masks zero.
    const auto* visual = DefaultVisual(connection_.value, DefaultScreen(connection_.value));
    const auto red = image->red_mask ? image->red_mask : visual->red_mask;
    const auto green = image->green_mask ? image->green_mask : visual->green_mask;
    const auto blue = image->blue_mask ? image->blue_mask : visual->blue_mask;
    if (image->bits_per_pixel != 32 || image->byte_order != LSBFirst || red != 0xff0000 || green != 0xff00 || blue != 0xff)
      throw std::runtime_error("This capture backend requires an SDR 24/32-bit desktop");
    CaptureFrame frame{static_cast<unsigned>(area.width), static_cast<unsigned>(area.height), {}};
    frame.bgra.resize(std::size_t(area.width) * area.height * 4);
    for (int y = 0; y < area.height; ++y)
      std::memcpy(frame.bgra.data() + std::size_t(y) * area.width * 4,
          image->data + std::size_t(y) * image->bytes_per_line, std::size_t(area.width) * 4);
    for (std::size_t i = 3; i < frame.bgra.size(); i += 4) frame.bgra[i] = 255;
    if (cursor_) {
      auto* cursor = XFixesGetCursorImage(connection_.value);
      if (cursor) {
        for (unsigned y = 0; y < cursor->height; ++y) for (unsigned x = 0; x < cursor->width; ++x) {
          const int dx = cursor->x - cursor->xhot + int(x) - area.x;
          const int dy = cursor->y - cursor->yhot + int(y) - area.y;
          if (dx < 0 || dy < 0 || dx >= area.width || dy >= area.height) continue;
          const auto argb = cursor->pixels[y * cursor->width + x];
          const auto alpha = (argb >> 24) & 255;
          auto* out = frame.bgra.data() + (std::size_t(dy) * area.width + dx) * 4;
          for (unsigned c = 0; c < 3; ++c)
            out[c] = static_cast<std::uint8_t>(std::min(255UL, ((argb >> (c*8)) & 255) + (out[c] * (255-alpha) + 127)/255));
        }
        XFree(cursor);
      }
    }
    if (!guard.ok()) throw std::runtime_error("Capture connection failed");
    return frame;
  }
 private:
  using NamePixmap = Pixmap(*)(Display*, Window);
  using Redirect = void(*)(Display*, Window, int);
  static constexpr int kRedirectAutomatic = 0; // CompositeRedirectAutomatic
  // XCloseDisplay invokes extension hooks: unload XComposite only afterwards.
  std::unique_ptr<void, int(*)(void*)> composite_{nullptr, dlclose};
  Connection connection_;
  CaptureTarget target_;
  bool cursor_{};
  NamePixmap name_pixmap_{};
  Redirect redirect_{};
  Pixmap pixmap_{};
};
} // namespace
std::vector<CaptureTarget> recording_targets(std::span<const std::uint64_t> excluded) {
  Connection connection; auto* display = connection.value; Guard guard(display);
  const auto root = DefaultRootWindow(display);
  const auto desktop = geometry(display, root);
  std::vector<CaptureTarget> result{{0, "Desktop / region (physical pixels)", desktop}};
  for (const auto window : property(display, root, "_NET_CLIENT_LIST")) {
    if (std::ranges::find(excluded, window) != excluded.end()) continue;
    const auto name = window_name(display, window); if (name.empty()) continue;
    try { result.push_back({window, name, geometry(display, window)}); } catch (...) { /* Unmapped target. */ }
  }
  return result;
}
std::unique_ptr<NativeCapture> open_capture(const CaptureTarget& target, bool cursor) {
  return std::make_unique<Capture>(target, cursor);
}
namespace {
constexpr const char* restore_property = "_VECTO_RECORDING_RESTORE";
constexpr const char* motif_property = "_MOTIF_WM_HINTS";
constexpr const char* window_states[] = {"_NET_WM_STATE_MAXIMIZED_HORZ", "_NET_WM_STATE_MAXIMIZED_VERT", "_NET_WM_STATE_FULLSCREEN"};
void set_property(Display* display, Window window, const char* name, const std::vector<unsigned long>& values) {
  const auto atom = XInternAtom(display, name, False);
  if (values.empty()) XDeleteProperty(display, window, atom);
  else XChangeProperty(display, window, atom, atom, 32, PropModeReplace,
      reinterpret_cast<const unsigned char*>(values.data()), int(values.size()));
}
void window_message(Display* display, Window window, const char* name, std::array<long, 5> data) {
  XEvent event{}; event.xclient.type = ClientMessage; event.xclient.window = window;
  event.xclient.message_type = XInternAtom(display, name, False); event.xclient.format = 32;
  std::copy(data.begin(), data.end(), event.xclient.data.l);
  XSendEvent(display, DefaultRootWindow(display), False, SubstructureRedirectMask | SubstructureNotifyMask, &event);
}
void resize_window(Display* display, Window window, CaptureArea area) {
  // StaticGravity specifies the client origin, independent of current WM borders.
  window_message(display, window, "_NET_MOVERESIZE_WINDOW",
      {StaticGravity | (15 << 8) | (1 << 12), area.x, area.y, area.width, area.height});
}
unsigned state_bits(Display* display, Window window) {
  const auto states = property(display, window, "_NET_WM_STATE"); unsigned bits{};
  for (unsigned i = 0; i < 3; ++i)
    if (std::ranges::find(states, XInternAtom(display, window_states[i], False)) != states.end()) bits |= 1u << i;
  return bits;
}
void set_states(Display* display, Window window, unsigned bits) {
  for (unsigned i = 0; i < 3; ++i)
    window_message(display, window, "_NET_WM_STATE", {bool(bits & (1u << i)), long(XInternAtom(display, window_states[i], False)), 0, 1, 0});
}
std::vector<unsigned long> hidden_motif(std::vector<unsigned long> values) {
  values.resize(std::max<std::size_t>(5, values.size())); values[0] |= 2; values[2] = 0; return values;
}
bool undecorated(Display* display, Window window) {
  const auto frame = property(display, window, "_NET_FRAME_EXTENTS");
  if (frame.size() == 4 && std::ranges::all_of(frame, [](auto extent) { return extent == 0; })) return true;
  // Mutter can leave old frame extents after destroying its decoration window.
  // Verify the actual native parent as well, rather than trusting stale metadata.
  Window root{}, parent{}, *children{}; unsigned count{};
  const bool queried = XQueryTree(display, window, &root, &parent, &children, &count);
  if (children) XFree(children);
  return queried && parent == root;
}
// A journal lives on the target window itself: it survives a recorder crash, but
// cannot attach to an unrelated window that later reuses the native ID.
bool restore_window(Display* display, Window window, const std::vector<unsigned long>& journal) {
  if (journal.size() < 12 || journal[0] != 1 || journal[7] > 64 || journal.size() != 12 + journal[7])
    throw std::runtime_error("Unrecognized recording window restoration data");
  const std::vector<unsigned long> motif(journal.begin() + 12, journal.end());
  CaptureArea original{int(std::int32_t(journal[2])), int(std::int32_t(journal[3])), int(journal[4]), int(journal[5])};
  bool attributable{};
  {
    Guard guard(display);
    const auto current = geometry(display, window, false);
    attributable = current.width == int(journal[8]) && current.height == int(journal[9]);
    const auto expected_motif = journal[10] ? hidden_motif(motif) : motif;
    if (property(display, window, motif_property) == expected_motif) set_property(display, window, motif_property, motif);
    else attributable = false;
    if (attributable) set_states(display, window, 0);
    if (!guard.ok()) throw std::runtime_error("Cannot restore the recording target");
  }
  // Reparenting into the restored native frame is asynchronous. Positioning
  // before that completes lets the WM offset the client by its title-bar height.
  for (int attempt = 0; attributable && attempt < 75; ++attempt) {
    bool ready{};
    { Guard guard(display); ready = undecorated(display, window) == bool(journal[11]) && state_bits(display, window) == 0 && guard.ok(); }
    if (ready) break;
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
  if (attributable) { Guard guard(display); resize_window(display, window, original); set_states(display, window, unsigned(journal[6])); }
  bool restored = !attributable;
  CaptureArea actual{};
  for (int attempt = 0; attributable && attempt < 75; ++attempt) {
    {
      Guard guard(display); const auto current = actual = geometry(display, window, false);
      restored = (journal[6] || (current.width == original.width && current.height == original.height &&
          current.x == original.x && current.y == original.y)) &&
          state_bits(display, window) == journal[6] && property(display, window, motif_property) == motif &&
          undecorated(display, window) == bool(journal[11]);
      if (restored && guard.ok()) break;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
  if (!restored) throw std::runtime_error("The window manager refused to restore the application: actual " +
      std::to_string(actual.width) + " × " + std::to_string(actual.height) + " at " + std::to_string(actual.x) + ", " + std::to_string(actual.y) +
      "; original " + std::to_string(original.width) + " × " + std::to_string(original.height) + " at " +
      std::to_string(original.x) + ", " + std::to_string(original.y));
  { Guard guard(display); set_property(display, window, restore_property, {}); }
  return attributable;
}
} // namespace
struct RecordingWindow::Impl final {
  Connection connection;
  Window window;
  bool hide_supported{};
  bool changed{};
  std::vector<unsigned long> journal;
  explicit Impl(Window id) : window(id) {
    if (!window) throw std::runtime_error("Choose an application window to resize");
    std::vector<unsigned long> previous;
    { Guard guard(connection.value); previous = property(connection.value, window, restore_property); }
    if (!previous.empty()) {
      if (previous.size() < 2 || previous[1] == 0 || previous[1] > 0x7fffffff ||
          kill(int(previous[1]), 0) == 0 || errno != ESRCH)
        throw std::runtime_error("This application is already controlled by a recorder");
      restore_window(connection.value, window, previous);
    }
    Guard guard(connection.value);
    const auto original = geometry(connection.value, window);
    const auto frame = property(connection.value, window, "_NET_FRAME_EXTENTS");
    hide_supported = frame.size() == 4 && frame[2] > 0;
    const auto motif = property(connection.value, window, motif_property);
    journal = {1, static_cast<unsigned long>(getpid()), std::uint32_t(original.x),
        std::uint32_t(original.y), unsigned(original.width), unsigned(original.height),
        state_bits(connection.value, window), motif.size(), unsigned(original.width), unsigned(original.height), 0,
        undecorated(connection.value, window)};
    journal.insert(journal.end(), motif.begin(), motif.end());
    if (!guard.ok()) throw std::runtime_error("Recording target is unavailable");
  }
};
RecordingWindow::RecordingWindow(std::uint64_t window) : impl_(std::make_unique<Impl>(window)) {}
RecordingWindow::~RecordingWindow() { try { restore(); } catch (...) { /* Journal remains for recovery. */ } }
CaptureArea RecordingWindow::area() const {
  Guard guard(impl_->connection.value); const auto result = geometry(impl_->connection.value, impl_->window);
  if (!guard.ok()) throw std::runtime_error("Recording target is unavailable"); return result;
}
bool RecordingWindow::can_hide_title_bar() const { return impl_->hide_supported; }
CaptureArea RecordingWindow::configure(int width, int height, bool hide_title_bar) {
  if (width < 1 || height < 1 || width > 4096 || height > 2160)
    throw std::runtime_error("Recording size must be within 4096 × 2160 physical pixels");
  if (hide_title_bar && !can_hide_title_bar())
    throw std::runtime_error("This application's title bar is client-drawn; native hiding is unavailable");
  auto* display = impl_->connection.value; const auto window = impl_->window;
  const auto current = area(); auto& journal = impl_->journal;
  if (!impl_->changed && !hide_title_bar && current.width == width && current.height == height) return current;
  if (!impl_->changed && journal[6]) {
    { Guard guard(display); set_property(display, window, restore_property, journal); set_states(display, window, 0); }
    // Read the WM's saved normal geometry before replacing it with our size.
    for (int attempt = 0; attempt < 75; ++attempt) {
      bool normal{};
      { Guard guard(display); normal = state_bits(display, window) == 0; }
      if (normal) break;
      std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    const auto normal = area();
    journal[2] = std::uint32_t(normal.x); journal[3] = std::uint32_t(normal.y);
    journal[4] = unsigned(normal.width); journal[5] = unsigned(normal.height);
  }
  impl_->changed = true;
  journal[8] = unsigned(width); journal[9] = unsigned(height); journal[10] = hide_title_bar;
  {
    Guard guard(display);
    set_property(display, window, restore_property, journal); // Before the first external change.
    const std::vector<unsigned long> motif(journal.begin() + 12, journal.end());
    set_property(display, window, motif_property, hide_title_bar ? hidden_motif(motif) : motif);
    set_states(display, window, 0);
    resize_window(display, window, {current.x, current.y, width, height});
    if (!guard.ok()) throw std::runtime_error("Cannot resize the recording target");
  }
  CaptureArea actual{}; bool hidden{};
  for (int attempt = 0; attempt < 75; ++attempt) {
    {
      Guard guard(display); actual = geometry(display, window); hidden = undecorated(display, window);
      if (actual.width == width && actual.height == height &&
          (hide_title_bar ? hidden : (!impl_->hide_supported || !hidden)) && guard.ok()) break;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
  journal[8] = unsigned(actual.width); journal[9] = unsigned(actual.height);
  { Guard guard(display); set_property(display, window, restore_property, journal); }
  if (actual.width != width || actual.height != height)
    throw std::runtime_error("Application accepted " + std::to_string(actual.width) + " × " + std::to_string(actual.height) +
        "; requested " + std::to_string(width) + " × " + std::to_string(height) + " physical pixels");
  if (hide_title_bar && !hidden) {
    Guard guard(display); const auto extents = property(display, window, "_NET_FRAME_EXTENTS");
    std::string remaining; for (const auto value : extents) remaining += " " + std::to_string(value);
    std::string hints; for (const auto value : property(display, window, motif_property)) hints += " " + std::to_string(value);
    const auto manager = property(display, DefaultRootWindow(display), "_NET_SUPPORTING_WM_CHECK");
    const auto name = manager.empty() ? std::string("unknown") : window_name(display, manager.front());
    throw std::runtime_error("The window manager did not remove the application title bar (" + name +
        "; native frame extents:" + remaining + "; decoration hints:" + hints + ")");
  }
  return actual;
}
void RecordingWindow::restore() {
  auto* display = impl_->connection.value; const auto window = impl_->window;
  std::vector<unsigned long> journal;
  {
    Guard guard(display); journal = property(display, window, restore_property);
    if (!guard.ok() || journal.empty()) return; // A destroyed target owns no state to restore.
  }
  if (journal != impl_->journal) throw std::runtime_error("Recording window ownership changed; restoration skipped");
  if (!restore_window(display, window, journal))
    throw std::runtime_error("Application geometry or decorations changed externally; those changes were kept");
  impl_->changed = false;
}
struct RecordingHotkey::Impl final {
  Connection connection;
  int code{};
  std::vector<unsigned> modifiers;
  Impl() {
    auto* display = connection.value; Guard guard(display);
    code = XKeysymToKeycode(display, XK_F12);
    unsigned num_mask{};
    auto* mapping = XGetModifierMapping(display);
    const auto num = XKeysymToKeycode(display, XK_Num_Lock);
    for (unsigned mod = 0; mod < 8; ++mod) for (int i = 0; i < mapping->max_keypermod; ++i)
      if (mapping->modifiermap[mod * mapping->max_keypermod + i] == num) num_mask |= 1u << mod;
    XFreeModifiermap(mapping);
    for (auto locks : {0u, unsigned(LockMask), num_mask, num_mask | unsigned(LockMask)}) {
      const unsigned mask = ControlMask | ShiftMask | locks;
      if (std::ranges::find(modifiers, mask) != modifiers.end()) continue;
      modifiers.push_back(mask);
      XGrabKey(display, code, mask, DefaultRootWindow(display), False, GrabModeAsync, GrabModeAsync);
    }
    if (!code || !guard.ok()) {
      for (const auto mod : modifiers) XUngrabKey(display, code, mod, DefaultRootWindow(display));
      throw std::runtime_error("Global stop shortcut Ctrl+Shift+F12 is already in use; free it before recording");
    }
  }
  ~Impl() {
    Guard guard(connection.value);
    for (const auto mod : modifiers) XUngrabKey(connection.value, code, mod, DefaultRootWindow(connection.value));
  }
};
RecordingHotkey::RecordingHotkey() : impl_(std::make_unique<Impl>()) {}
RecordingHotkey::~RecordingHotkey() = default;
bool RecordingHotkey::activated() {
  bool result = false;
  while (XPending(impl_->connection.value)) {
    XEvent event{}; XNextEvent(impl_->connection.value, &event);
    if (event.type == KeyPress && event.xkey.keycode == unsigned(impl_->code)) result = true;
  }
  return result;
}
} // namespace vecto::application
