#pragma once
#ifndef _WIN32
#include "../linux/gradient_sampler_button.hpp"
#else
#pragma once

#include "async_color_sampling.hpp"
#include "vecto/core/material.hpp"

#include <windows.h>
#include <QtCore/QMetaObject>
#include <QtCore/QTimer>
#include <QtWidgets/QPushButton>

#include <algorithm>
#include <cmath>
#include <functional>
#include <vector>

namespace vecto::ui::windows {

// Explicit desktop sampler. A transparent, non-activating native overlay owns
// the sampling stroke across the virtual desktop. Underlying applications never
// receive the click, while ordinary pointer movement and a native crosshair stay
// visible. External pixels use one explicit snapshot; canvas pixels use the
// registered working-color source so the display view never becomes source intent.
class GradientSamplerButton final : public QPushButton {
 public:
  struct Callbacks final {
    std::function<int()> spacing;
    std::function<void(std::vector<core::GradientSample>)> completed;
    std::function<void()> canceled;
  };

  explicit GradientSamplerButton(Callbacks callbacks, QWidget* parent = nullptr)
      : QPushButton(QStringLiteral("Sample"), parent), callbacks_(std::move(callbacks)) {
    setObjectName(QStringLiteral("GradientSampleButton"));
    setAccessibleName(QStringLiteral("Sample a gradient with the next screen click and drag"));
    setToolTip(QStringLiteral(
        "Click Sample, then drag to sample canvas working color or the external screen "
        "(assumed sRGB); Escape cancels"));
    setCheckable(true);
    cancel_poll_.setInterval(16);
    connect(&cancel_poll_, &QTimer::timeout, this, [this] {
      if (armed_ && (GetAsyncKeyState(VK_ESCAPE) & 0x8000) != 0) cancel();
    });
    connect(this, &QPushButton::clicked, this, [this](bool checked) {
      if (checked) arm(); else cancel();
    });
  }
  ~GradientSamplerButton() override { stop_capture(); }
  void cancelSampling() { if (armed_) cancel(); }
  void setPublicationGuard(std::function<std::function<bool()>()> guard) { guard_factory_ = std::move(guard); }

 private:
  struct Sample final { double distance{}; CanvasColorSample source; };

  static LRESULT CALLBACK overlay_window_proc(
      HWND window, UINT message, WPARAM wparam, LPARAM lparam) {
    auto* sampler = reinterpret_cast<GradientSamplerButton*>(
        GetWindowLongPtrW(window, GWLP_USERDATA));
    if (message == WM_NCCREATE) {
      const auto* create = reinterpret_cast<const CREATESTRUCTW*>(lparam);
      sampler = static_cast<GradientSamplerButton*>(create->lpCreateParams);
      SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(sampler));
    }
    if (!sampler) return DefWindowProcW(window, message, wparam, lparam);
    switch (message) {
      case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
      case WM_SETCURSOR:
        SetCursor(LoadCursorW(nullptr, IDC_CROSS)); return TRUE;
      case WM_LBUTTONDOWN: {
        POINT point{}; GetCursorPos(&point); SetCapture(window);
        sampler->begin_stroke(point); return 0;
      }
      case WM_MOUSEMOVE: {
        if (sampler->dragging_) {
          POINT point{}; GetCursorPos(&point); sampler->continue_stroke(point);
        }
        SetCursor(LoadCursorW(nullptr, IDC_CROSS)); return 0;
      }
      case WM_LBUTTONUP: {
        if (!sampler->dragging_ || sampler->finishing_) return 0;
        POINT point{}; GetCursorPos(&point); ReleaseCapture();
        sampler->finishing_ = true;
        QMetaObject::invokeMethod(sampler, [sampler, point] {
          if (sampler->armed_) sampler->finish_stroke(point);
        }, Qt::QueuedConnection);
        return 0;
      }
      case WM_RBUTTONDOWN:
        if (sampler->armed_) {
          sampler->finishing_ = true; ReleaseCapture();
          QMetaObject::invokeMethod(sampler, [sampler] {
            if (sampler->armed_) sampler->cancel();
          }, Qt::QueuedConnection);
        }
        return 0;
      case WM_ERASEBKGND: return 1;
      case WM_PAINT: {
        PAINTSTRUCT paint{}; const HDC dc = BeginPaint(window, &paint);
        FillRect(dc, &paint.rcPaint, static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)));
        EndPaint(window, &paint); return 0;
      }
      default: return DefWindowProcW(window, message, wparam, lparam);
    }
  }

  static bool register_overlay_class() {
    static const bool registered = [] {
      WNDCLASSEXW type{}; type.cbSize = sizeof(type);
      type.lpfnWndProc = overlay_window_proc;
      type.hInstance = GetModuleHandleW(nullptr);
      type.hCursor = LoadCursorW(nullptr, IDC_CROSS);
      type.hbrBackground = static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH));
      type.lpszClassName = L"VectoGradientSamplerOverlay";
      return RegisterClassExW(&type) != 0 || GetLastError() == ERROR_CLASS_ALREADY_EXISTS;
    }();
    return registered;
  }

  bool create_overlay() {
    if (!register_overlay_class()) return false;
    overlay_ = CreateWindowExW(
        WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_LAYERED,
        L"VectoGradientSamplerOverlay", L"", WS_POPUP,
        screen_x_, screen_y_, screen_width_, screen_height_,
        nullptr, nullptr, GetModuleHandleW(nullptr), this);
    if (!overlay_) return false;
    // Alpha 1 remains hit-testable while being visually imperceptible.
    if (!SetLayeredWindowAttributes(overlay_, 0, 1, LWA_ALPHA)) return false;
    ShowWindow(overlay_, SW_SHOWNOACTIVATE);
    SetWindowPos(overlay_, HWND_TOPMOST, screen_x_, screen_y_, screen_width_, screen_height_,
                 SWP_NOACTIVATE | SWP_SHOWWINDOW);
    SetCursor(LoadCursorW(nullptr, IDC_CROSS));
    return true;
  }

  void arm() {
    publication_valid_ = guard_factory_ ? guard_factory_() : std::function<bool()>{};
    if (!capture_screen() || !create_overlay()) { stop_capture(); return; }
    armed_ = true; dragging_ = false; finishing_ = false;
    interval_ = std::clamp(callbacks_.spacing ? callbacks_.spacing() : 12, 1, 128);
    setText(QStringLiteral("Drag to sample…")); cancel_poll_.start();
  }
  void begin_stroke(POINT point) {
    if (!armed_ || dragging_ || finishing_) return;
    dragging_ = true; last_ = point; distance_ = 0.0; until_next_ = interval_;
    samples_.clear(); append_sample(point, 0.0);
  }
  void continue_stroke(POINT point) {
    if (armed_ && dragging_) sample_segment(point);
  }
  void finish_stroke(POINT point) {
    if (!armed_ || !dragging_) return;
    sample_segment(point);
    if (distance_ > 1.0e-9 &&
        (samples_.empty() || samples_.back().distance < distance_))
      append_sample(point, distance_);
    dragging_ = false; finishing_ = true;
    if (samples_.size() < 2 || distance_ <= 1.0e-9) { cancel(); return; }
    setText(QStringLiteral("Reading colors…"));
    std::vector<CanvasColorSample> sources;
    for (const auto& sample : samples_) sources.push_back(sample.source);
    readback_.start(sources, [this](auto colors) {
      if (!colors || (publication_valid_ && !publication_valid_())) { cancel(); return; }
      std::vector<core::GradientSample> result;
      for (std::size_t i=0; i<colors->size(); ++i)
        result.push_back({std::clamp(samples_[i].distance/distance_,0.0,1.0),(*colors)[i]});
      result.front().offset=0; result.back().offset=1;
      stop_capture();
      if (callbacks_.completed) callbacks_.completed(std::move(result));
    });
  }

  void cancel() {
    const bool notify = armed_; stop_capture();
    if (notify && callbacks_.canceled) callbacks_.canceled();
  }
  void append_sample(POINT point, double distance) {
    if (!capture_bits_ || samples_.size() >= 1024U ||
        point.x < screen_x_ || point.y < screen_y_ ||
        point.x >= screen_x_ + screen_width_ || point.y >= screen_y_ + screen_height_) return;
    const auto canvas = sample_canvas_color(point, overlay_);
    if (canvas.claimed) {
      samples_.push_back({distance,canvas});
      return;
    }
    const auto offset = (static_cast<std::size_t>(point.y - screen_y_) * screen_width_ +
                         static_cast<std::size_t>(point.x - screen_x_)) * 4U;
    samples_.push_back({distance,
        {false, core::Color{capture_bits_[offset + 2U], capture_bits_[offset + 1U], capture_bits_[offset], 255}}});
  }
  void sample_segment(POINT current) {
    const double dx = current.x - last_.x, dy = current.y - last_.y;
    const double segment = std::hypot(dx, dy);
    if (segment <= 1.0e-9) return;
    double consumed{};
    while (segment - consumed + 1.0e-9 >= until_next_ && samples_.size() < 1023U) {
      consumed += until_next_;
      const double amount = consumed / segment;
      const POINT point{static_cast<LONG>(std::lround(last_.x + dx * amount)),
                        static_cast<LONG>(std::lround(last_.y + dy * amount))};
      append_sample(point, distance_ + consumed); until_next_ = interval_;
    }
    until_next_ -= segment - consumed; distance_ += segment; last_ = current;
  }
  bool capture_screen() {
    screen_x_ = GetSystemMetrics(SM_XVIRTUALSCREEN);
    screen_y_ = GetSystemMetrics(SM_YVIRTUALSCREEN);
    screen_width_ = GetSystemMetrics(SM_CXVIRTUALSCREEN);
    screen_height_ = GetSystemMetrics(SM_CYVIRTUALSCREEN);
    if (screen_width_ <= 0 || screen_height_ <= 0) return false;
    screen_dc_ = GetDC(nullptr); if (!screen_dc_) return false;
    capture_dc_ = CreateCompatibleDC(screen_dc_); if (!capture_dc_) return false;
    BITMAPINFO info{}; info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = screen_width_; info.bmiHeader.biHeight = -screen_height_;
    info.bmiHeader.biPlanes = 1; info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;
    void* bits{};
    capture_bitmap_ = CreateDIBSection(screen_dc_, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!capture_bitmap_ || !bits) return false;
    capture_previous_ = SelectObject(capture_dc_, capture_bitmap_);
    if (!BitBlt(capture_dc_, 0, 0, screen_width_, screen_height_, screen_dc_,
                screen_x_, screen_y_, SRCCOPY | CAPTUREBLT)) return false;
    capture_bits_ = static_cast<std::uint8_t*>(bits); return true;
  }
  void stop_capture() {
    readback_.cancel();
    cancel_poll_.stop();
    if (GetCapture() == overlay_) ReleaseCapture();
    if (overlay_) { DestroyWindow(overlay_); overlay_ = nullptr; }
    if (capture_dc_ && capture_previous_) SelectObject(capture_dc_, capture_previous_);
    if (capture_bitmap_) { DeleteObject(capture_bitmap_); capture_bitmap_ = nullptr; }
    if (capture_dc_) { DeleteDC(capture_dc_); capture_dc_ = nullptr; }
    if (screen_dc_) { ReleaseDC(nullptr, screen_dc_); screen_dc_ = nullptr; }
    capture_previous_ = nullptr; capture_bits_ = nullptr;
    armed_ = false; dragging_ = false; finishing_ = false; samples_.clear();
    setChecked(false); setText(QStringLiteral("Sample"));
  }

  Callbacks callbacks_;
  std::vector<Sample> samples_;
  QTimer cancel_poll_;
  ScreenColorReadback readback_;
  std::function<std::function<bool()>()> guard_factory_;
  std::function<bool()> publication_valid_;
  HWND overlay_{};
  HDC screen_dc_{}, capture_dc_{};
  HBITMAP capture_bitmap_{};
  HGDIOBJ capture_previous_{};
  std::uint8_t* capture_bits_{};
  POINT last_{};
  double distance_{}, until_next_{};
  int interval_{12};
  int screen_x_{}, screen_y_{}, screen_width_{}, screen_height_{};
  bool armed_{}, dragging_{}, finishing_{};
};

}  // namespace vecto::ui::windows

#endif
