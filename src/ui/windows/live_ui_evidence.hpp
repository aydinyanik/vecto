#pragma once

#include "product_canvas.hpp"
#include "vecto/core/published_frame.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/text_commands.hpp"

#include <windows.h>
#include <QtCore/QDir>
#include <QtCore/QThread>
#include <QtGui/QCursor>
#include <QtGui/QImage>
#include <QtGui/QScreen>
#include <QtWidgets/QApplication>
#include <QtWidgets/QFrame>
#include <QtWidgets/QPlainTextEdit>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <vector>

namespace vecto::ui::windows {

struct LiveUiEvidence final {
  bool authoritative_blue{};
  bool selection_outline{};
  bool ten_handles{};
  bool no_overlay_trails{};
  bool real_handle_hit{};
  bool text_caret{};
  bool control_a_highlight{};
  bool area_text_frame{};
  QString overlay_capture;
  QString caret_capture;
  QString selection_capture;
  std::vector<double> presented_latency_ms;

  [[nodiscard]] bool passed() const noexcept {
    return authoritative_blue && selection_outline && ten_handles && no_overlay_trails &&
        real_handle_hit && text_caret && control_a_highlight && area_text_frame;
  }
};

inline void drain_native_input() {
  QApplication::processEvents(QEventLoop::AllEvents, 50);
  using DwmFlushFunction = HRESULT(WINAPI*)();
  static const auto flush = reinterpret_cast<DwmFlushFunction>(
      GetProcAddress(GetModuleHandleW(L"dwmapi.dll"), "DwmFlush"));
  if (flush) (void)flush();
  QThread::msleep(60);
  QApplication::processEvents(QEventLoop::AllEvents, 50);
  if (flush) (void)flush();
}

inline void settle_compositor_for_capture() {
  QApplication::processEvents(QEventLoop::AllEvents, 100);
  using DwmFlushFunction = HRESULT(WINAPI*)();
  static const auto flush = reinterpret_cast<DwmFlushFunction>(
      GetProcAddress(GetModuleHandleW(L"dwmapi.dll"), "DwmFlush"));
  if (flush) (void)flush();
  QThread::msleep(1000);
  QApplication::processEvents(QEventLoop::AllEvents, 100);
  if (flush) (void)flush();
}

inline bool send_real_mouse_button(bool down) {
  INPUT input{};
  input.type = INPUT_MOUSE;
  input.mi.dwFlags = down ? MOUSEEVENTF_LEFTDOWN : MOUSEEVENTF_LEFTUP;
  return SendInput(1, &input, sizeof(input)) == 1;
}

inline bool send_real_mouse_move(QPoint global) {
  const int left = GetSystemMetrics(SM_XVIRTUALSCREEN);
  const int top = GetSystemMetrics(SM_YVIRTUALSCREEN);
  const int width = GetSystemMetrics(SM_CXVIRTUALSCREEN);
  const int height = GetSystemMetrics(SM_CYVIRTUALSCREEN);
  if (width <= 1 || height <= 1) return false;
  INPUT input{};
  input.type = INPUT_MOUSE;
  input.mi.dx = static_cast<LONG>(std::llround(
      static_cast<double>(global.x() - left) * 65535.0 / (width - 1)));
  input.mi.dy = static_cast<LONG>(std::llround(
      static_cast<double>(global.y() - top) * 65535.0 / (height - 1)));
  input.mi.dwFlags = MOUSEEVENTF_MOVE | MOUSEEVENTF_ABSOLUTE | MOUSEEVENTF_VIRTUALDESK;
  return SendInput(1, &input, sizeof(input)) == 1;
}

inline bool send_real_unicode(QStringView text) {
  std::vector<INPUT> inputs;
  inputs.reserve(static_cast<std::size_t>(text.size()) * 2);
  for (const QChar character : text) {
    INPUT down{}, up{};
    down.type = up.type = INPUT_KEYBOARD;
    down.ki.wScan = up.ki.wScan = character.unicode();
    down.ki.dwFlags = KEYEVENTF_UNICODE;
    up.ki.dwFlags = KEYEVENTF_UNICODE | KEYEVENTF_KEYUP;
    inputs.push_back(down); inputs.push_back(up);
  }
  return !inputs.empty() && SendInput(static_cast<UINT>(inputs.size()), inputs.data(),
                                      sizeof(INPUT)) == inputs.size();
}

inline bool send_real_control_a() {
  INPUT inputs[4]{};
  for (auto& input : inputs) input.type = INPUT_KEYBOARD;
  inputs[0].ki.wVk = VK_CONTROL;
  inputs[1].ki.wVk = 'A';
  inputs[2].ki.wVk = 'A'; inputs[2].ki.dwFlags = KEYEVENTF_KEYUP;
  inputs[3].ki.wVk = VK_CONTROL; inputs[3].ki.dwFlags = KEYEVENTF_KEYUP;
  return SendInput(4, inputs, sizeof(INPUT)) == 4;
}

inline QImage capture_desktop_rect(RECT area) {
  const int width = area.right - area.left, height = area.bottom - area.top;
  if (width <= 0 || height <= 0) return {};
  struct CaptureResources final {
    HDC screen{};
    HDC memory{};
    HBITMAP bitmap{};
    HGDIOBJ previous{};
    ~CaptureResources() {
      if (memory && previous) SelectObject(memory, previous);
      if (bitmap) DeleteObject(bitmap);
      if (memory) DeleteDC(memory);
      if (screen) ReleaseDC(nullptr, screen);
    }
  } resources;
  resources.screen = GetDC(nullptr);
  if (!resources.screen) return {};
  resources.memory = CreateCompatibleDC(resources.screen);
  if (!resources.memory) return {};
  BITMAPINFO info{}; info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
  info.bmiHeader.biWidth = width; info.bmiHeader.biHeight = -height;
  info.bmiHeader.biPlanes = 1; info.bmiHeader.biBitCount = 32;
  info.bmiHeader.biCompression = BI_RGB;
  void* pixels{};
  resources.bitmap = CreateDIBSection(resources.screen, &info, DIB_RGB_COLORS,
                                       &pixels, nullptr, 0);
  if (!resources.bitmap) return {};
  resources.previous = SelectObject(resources.memory, resources.bitmap);
  if (!resources.previous || resources.previous == HGDI_ERROR) return {};
  const BOOL copied = BitBlt(resources.memory, 0, 0, width, height, resources.screen,
                             area.left, area.top,
                             SRCCOPY | CAPTUREBLT);
  QImage image;
  if (copied) image = QImage(static_cast<uchar*>(pixels), width, height, width * 4,
                              QImage::Format_RGB32).copy();
  return image;
}

// SendInput and GDI capture work in physical desktop pixels; Qt's mapToGlobal returns
// logical points, which differ once the display scale is not 100%.
inline QPoint physical_global(const QWidget& widget, QPoint local) {
  RECT area{};
  if (!GetWindowRect(reinterpret_cast<HWND>(widget.winId()), &area)) return widget.mapToGlobal(local);
  const double x_scale = static_cast<double>(area.right - area.left) / std::max(1, widget.width());
  const double y_scale = static_cast<double>(area.bottom - area.top) / std::max(1, widget.height());
  return {area.left + qRound(local.x() * x_scale), area.top + qRound(local.y() * y_scale)};
}

inline QImage externally_composed_native_widget(QWidget& widget) {
  RECT area{};
  return GetWindowRect(reinterpret_cast<HWND>(widget.winId()), &area)
      ? capture_desktop_rect(area) : QImage{};
}

inline QImage externally_composed_canvas(ProductCanvas& canvas) {
  return externally_composed_native_widget(canvas);
}

inline QImage externally_composed_canvas_region(ProductCanvas& canvas, QRect logical) {
  RECT canvas_area{};
  if (!GetWindowRect(reinterpret_cast<HWND>(canvas.winId()), &canvas_area)) return {};
  const double x_scale = static_cast<double>(canvas_area.right - canvas_area.left) /
      std::max(1, canvas.width());
  const double y_scale = static_cast<double>(canvas_area.bottom - canvas_area.top) /
      std::max(1, canvas.height());
  RECT area{canvas_area.left + qRound(logical.left() * x_scale),
            canvas_area.top + qRound(logical.top() * y_scale),
            canvas_area.left + qRound((logical.right() + 1) * x_scale),
            canvas_area.top + qRound((logical.bottom() + 1) * y_scale)};
  return capture_desktop_rect(area);
}

inline QRect image_rect_for(const QImage& image, const ProductCanvas& canvas, QRect logical) {
  const double x_scale = static_cast<double>(image.width()) / std::max(1, canvas.width());
  const double y_scale = static_cast<double>(image.height()) / std::max(1, canvas.height());
  return QRect(qRound(logical.x() * x_scale), qRound(logical.y() * y_scale),
               std::max(1, qRound(logical.width() * x_scale)),
               std::max(1, qRound(logical.height() * y_scale))).intersected(image.rect());
}

inline bool contains_color(const QImage& image, QRect area, QColor expected, int tolerance = 8) {
  area = area.intersected(image.rect());
  for (int y = area.top(); y <= area.bottom(); ++y) {
    for (int x = area.left(); x <= area.right(); ++x) {
      const QColor pixel = image.pixelColor(x, y);
      if (pixel.alpha() > 200 && std::abs(pixel.red() - expected.red()) <= tolerance &&
          std::abs(pixel.green() - expected.green()) <= tolerance &&
          std::abs(pixel.blue() - expected.blue()) <= tolerance) return true;
    }
  }
  return false;
}

inline bool contains_visible_warm_edge(const QImage& image, QRect area, double required_ratio) {
  area = area.intersected(image.rect());
  int warm{};
  for (int y = area.top(); y <= area.bottom(); ++y) for (int x = area.left(); x <= area.right(); ++x) {
    const QColor pixel = image.pixelColor(x, y);
    warm += pixel.red() > pixel.green() && pixel.red() - pixel.blue() >= 18 ? 1 : 0;
  }
  return !area.isEmpty() && warm >= qRound(area.width() * area.height() * required_ratio);
}

inline bool contains_dark_overlay_contamination(const QImage& image, QRect area) {
  area = area.intersected(image.rect());
  int dark{};
  for (int y = area.top(); y <= area.bottom(); ++y) {
    for (int x = area.left(); x <= area.right(); ++x) {
      const QColor pixel = image.pixelColor(x, y);
      dark += pixel.alpha() >= 240 && pixel.red() < 40 && pixel.green() < 40 &&
          pixel.blue() < 40 ? 1 : 0;
    }
  }
  return !area.isEmpty() && dark > std::max(2, area.width() / 50);
}

inline bool contains_visible_handle_fill(const QImage& image, QRect area) {
  area = area.intersected(image.rect());
  int light{};
  for (int y = area.top(); y <= area.bottom(); ++y) for (int x = area.left(); x <= area.right(); ++x) {
    const QColor pixel = image.pixelColor(x, y);
    light += pixel.lightness() >= 90 ? 1 : 0;
  }
  return !area.isEmpty() && light >= qRound(area.width() * area.height() * 0.12);
}

inline LiveUiEvidence run_live_ui_evidence(ProductCanvas& canvas, core::EditorServices& editor) {
  LiveUiEvidence evidence;
  auto* box = &canvas.selection_overlay();
  auto* text_editor = &canvas.text_editor_widget();
  if (!box || !text_editor || !box->overlay_visible()) return evidence;
  canvas.window()->activateWindow(); canvas.setFocus(Qt::OtherFocusReason);
  const HWND shell = reinterpret_cast<HWND>(canvas.window()->winId());
  ShowWindow(shell, SW_RESTORE);
  SetWindowPos(shell, HWND_TOPMOST, 0, 0, 0, 0,
               SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
  SetForegroundWindow(shell);
  canvas.update_overlays(); QApplication::processEvents();
  drain_native_input(); settle_compositor_for_capture();

  const QImage overlay = externally_composed_canvas(canvas);
  const QString prefix = QDir::tempPath() + QStringLiteral("/vecto-live-%1-")
      .arg(QCoreApplication::applicationPid());
  evidence.overlay_capture = prefix + QStringLiteral("overlay.png");
  overlay.save(evidence.overlay_capture);
  const QRect selected_pixels = image_rect_for(
      overlay, canvas, box->selection_geometry().adjusted(4, 4, -4, -4));
  evidence.authoritative_blue = contains_color(
      overlay, selected_pixels, QColor(QStringLiteral("#4C8DFF")), 10);
  QRect top_band = box->selection_geometry();
  const int top_edge = top_band.top();
  top_band.setTop(top_edge - 2); top_band.setBottom(top_edge + 2);
  QRect bottom_band = box->selection_geometry();
  const int bottom_edge = bottom_band.bottom();
  bottom_band.setTop(bottom_edge - 2); bottom_band.setBottom(bottom_edge + 2);
  const QRect top_pixels = image_rect_for(overlay, canvas, top_band);
  const QRect bottom_pixels = image_rect_for(overlay, canvas, bottom_band);
  evidence.selection_outline =
      contains_visible_warm_edge(overlay, top_pixels, 0.10) &&
      contains_visible_warm_edge(overlay, bottom_pixels, 0.10) &&
      !contains_dark_overlay_contamination(overlay, top_pixels) &&
      !contains_dark_overlay_contamination(overlay, bottom_pixels);
  int externally_visible_handles{};
  for (int index = 0; index < 10; ++index) {
    if (const auto handle = canvas.transform_handle_geometry(index)) {
      const QRect handle_pixels = image_rect_for(overlay, canvas, *handle);
      const bool visible = index == 8
          ? contains_visible_warm_edge(overlay, handle_pixels, 0.10)
          : contains_visible_handle_fill(overlay, handle_pixels);
      if (visible) {
        ++externally_visible_handles;
      }
    }
  }
  evidence.ten_handles = externally_visible_handles == 10;
  if (!evidence.selection_outline || !evidence.ten_handles) {
    RECT canvas_area{}; GetWindowRect(reinterpret_cast<HWND>(canvas.winId()), &canvas_area);
    std::fprintf(stderr,
        "live overlay geometry: pid=%lu canvas=%dx%d native=%ldx%ld capture=%dx%d box=%d,%d %dx%d visible_handles=%d\n",
        static_cast<unsigned long>(GetCurrentProcessId()),
        canvas.width(), canvas.height(), canvas_area.right - canvas_area.left,
        canvas_area.bottom - canvas_area.top, overlay.width(), overlay.height(),
        box->selection_geometry().x(), box->selection_geometry().y(),
        box->selection_geometry().width(), box->selection_geometry().height(),
        externally_visible_handles);
  }

  if (const auto east = canvas.transform_handle_geometry(3);
      east && editor.session.selection().primary) {
    const auto id = *editor.session.selection().primary;
    const auto* before = editor.session.document().transform_of(id);
    const double scale_before = before ? before->scale.x : 0.0;
    const auto* rectangle_before = editor.session.document().find_primitive(id);
    const double width_before = rectangle_before ? rectangle_before->width : 0.0;
    const QPoint start = physical_global(canvas, east->center());
    (void)send_real_mouse_move(start); drain_native_input();
    const bool pressed = send_real_mouse_button(true); drain_native_input();
    std::vector<QRect> previous_boxes;
    for (int delta : {7, 14, 21, 28}) {
      previous_boxes.push_back(box->selection_geometry());
      const int physical_delta = qRound(delta * canvas.devicePixelRatioF());
      const QPoint target = start + QPoint(physical_delta, 0);
      const auto sent = std::chrono::steady_clock::now();
      if (!send_real_mouse_move(target)) continue;
      bool composed{};
      while (std::chrono::steady_clock::now() - sent < std::chrono::milliseconds(250)) {
        QApplication::processEvents(QEventLoop::AllEvents, 5);
        using DwmFlushFunction = HRESULT(WINAPI*)();
        static const auto flush = reinterpret_cast<DwmFlushFunction>(
            GetProcAddress(GetModuleHandleW(L"dwmapi.dll"), "DwmFlush"));
        if (flush) (void)flush();
        RECT target_area{target.x() - 9, target.y() - 9,
                         target.x() + 10, target.y() + 10};
        const QImage target_pixels = capture_desktop_rect(target_area);
        if (contains_visible_warm_edge(target_pixels, target_pixels.rect(), 0.04)) {
          composed = true;
          evidence.presented_latency_ms.push_back(
              std::chrono::duration<double, std::milli>(
                  std::chrono::steady_clock::now() - sent).count());
          break;
        }
      }
      if (!composed) evidence.presented_latency_ms.push_back(250.0);
    }
    const bool released = send_real_mouse_button(false); drain_native_input();
    const QRect final_box = box->selection_geometry();
    const QImage final_overlay = externally_composed_canvas(canvas);
    evidence.no_overlay_trails = !final_overlay.isNull();
    for (const QRect prior : previous_boxes) {
      if (std::abs(prior.right() - final_box.right()) <= 4) continue;
      const QRect prior_only(prior.right() - 2, prior.top() + 14, 5,
                             std::max(1, prior.height() - 28));
      if (contains_visible_warm_edge(final_overlay,
              image_rect_for(final_overlay, canvas, prior_only), 0.05)) {
        evidence.no_overlay_trails = false;
        break;
      }
    }
    const auto* after = editor.session.document().transform_of(id);
    const auto* rectangle_after = editor.session.document().find_primitive(id);
    evidence.real_handle_hit = pressed && released && after &&
        (std::abs(after->scale.x - scale_before) > 1e-9 ||
         (rectangle_after && std::abs(rectangle_after->width - width_before) > 1e-9));
    if (evidence.real_handle_hit) {
      (void)editor.session.undo(); canvas.submit_scene(); canvas.update_overlays();
    }
  }
  if (!evidence.presented_latency_ms.empty()) {
    auto latency = evidence.presented_latency_ms;
    std::ranges::sort(latency);
    const auto percentile = [&](double quantile) {
      const auto index = static_cast<std::size_t>(
          std::ceil(quantile * static_cast<double>(latency.size()))) - 1;
      return latency[std::min(index, latency.size() - 1)];
    };
    std::fprintf(stderr, "VECTO_PRESENTED_INPUT_LATENCY samples=%zu p50_ms=%.3f p95_ms=%.3f\n",
                 latency.size(), percentile(0.50), percentile(0.95));
  }

  canvas.activate_text_tool();
  const QPoint area_start(canvas.width() * 3 / 10, canvas.height() * 2 / 10);
  const QPoint area_end(canvas.width() * 6 / 10, canvas.height() * 4 / 10);
  const bool area_input = send_real_mouse_move(physical_global(canvas, area_start));
  drain_native_input();
  const bool area_down = send_real_mouse_button(true);
  const bool area_move = send_real_mouse_move(physical_global(canvas, area_end));
  drain_native_input();
  const bool area_up = send_real_mouse_button(false);
  drain_native_input();
  const auto area_id = editor.session.text_edit() ? std::optional{editor.session.text_edit()->owner} : std::nullopt;
  const auto* area_intent = area_id ? editor.session.document().find_text(*area_id) : nullptr;
  const auto area_item_before = area_id ? std::ranges::find(
      editor.frame.scene().items, *area_id, &core::DrawItem::source)
      : editor.frame.scene().items.end();
  const core::Rect area_bounds = area_item_before != editor.frame.scene().items.end()
      ? area_item_before->transformed_bounds : core::Rect{};
  const bool created = area_input && area_down && area_move && area_up && area_intent &&
      area_intent->layout_mode == core::TextLayoutMode::area &&
      area_intent->frame_width > 0.0 && area_intent->frame_height > 0.0 &&
      !area_bounds.empty();
  if (created) {
    QApplication::setCursorFlashTime(100000);
    canvas.submit_scene(); canvas.update_overlays();
    text_editor->activateWindow(); text_editor->raise();
    text_editor->setFocus(Qt::OtherFocusReason); QApplication::processEvents(); drain_native_input();
    if (send_real_unicode(u"Live area text wraps inside its frame")) drain_native_input();
    const auto area_item_after = std::ranges::find(
        editor.frame.scene().items, *area_id, &core::DrawItem::source);
    evidence.area_text_frame = area_item_after != editor.frame.scene().items.end() &&
        area_item_after->transformed_bounds == area_bounds && area_item_after->text_layout &&
        area_item_after->text_layout->layout_bounds.width == area_intent->frame_width &&
        area_item_after->text_layout->layout_bounds.height == area_intent->frame_height;
    text_editor->ensureCursorVisible(); text_editor->viewport()->update();
    settle_compositor_for_capture();
    const QImage caret = externally_composed_native_widget(*text_editor);
    evidence.caret_capture = prefix + QStringLiteral("caret.png"); caret.save(evidence.caret_capture);
    const QRect cursor = text_editor->cursorRect(text_editor->textCursor());
    const QPoint cursor_editor = text_editor->mapFromGlobal(
        text_editor->viewport()->mapToGlobal(cursor.topLeft()));
    const QRect caret_area(cursor_editor.x() - 1, cursor_editor.y(),
                           std::max(4, text_editor->cursorWidth() + 3), cursor.height());
    const double caret_x_scale = static_cast<double>(caret.width()) / std::max(1, text_editor->width());
    const double caret_y_scale = static_cast<double>(caret.height()) / std::max(1, text_editor->height());
    // The caret can sit at the editor's right edge, so sample only inside the capture.
    const QRect caret_pixels = QRect(qRound(caret_area.x() * caret_x_scale),
                                     qRound(caret_area.y() * caret_y_scale),
                                     std::max(1, qRound(caret_area.width() * caret_x_scale)),
                                     std::max(1, qRound(caret_area.height() * caret_y_scale)))
                                   .intersected(caret.rect());
    int contrasting_pixels{};
    for (int y = caret_pixels.top(); y <= caret_pixels.bottom(); ++y) {
      for (int x = caret_pixels.left(); x <= caret_pixels.right(); ++x) {
        const QColor pixel = caret.pixelColor(x, y);
        const QColor beside = caret.pixelColor(std::min(caret.width() - 1,
            caret_pixels.right() + 3), y);
        const int delta = std::max({std::abs(pixel.red() - beside.red()),
                                    std::abs(pixel.green() - beside.green()),
                                    std::abs(pixel.blue() - beside.blue())});
        if (delta >= 18) ++contrasting_pixels;
      }
    }
    evidence.text_caret = contrasting_pixels >= std::max(3, caret_pixels.height() / 3);
    const bool selected = send_real_control_a(); drain_native_input();
    text_editor->ensureCursorVisible(); text_editor->viewport()->update();
    settle_compositor_for_capture();
    const QImage selection = externally_composed_native_widget(*text_editor);
    evidence.selection_capture = prefix + QStringLiteral("selection.png");
    selection.save(evidence.selection_capture);
    const QTextCursor selected_cursor = text_editor->textCursor();
    QTextCursor start_cursor = selected_cursor, end_cursor = selected_cursor;
    start_cursor.setPosition(selected_cursor.selectionStart());
    end_cursor.setPosition(selected_cursor.selectionEnd());
    const QPoint viewport_offset = text_editor->viewport()->pos();
    const QRect start_rect = text_editor->cursorRect(start_cursor).translated(viewport_offset);
    const QRect end_rect = text_editor->cursorRect(end_cursor).translated(viewport_offset);
    const QRect selected_logical(QPoint(std::min(start_rect.left(), end_rect.left()),
                                        std::min(start_rect.top(), end_rect.top())),
                                 QPoint(std::max(start_rect.right(), end_rect.right()),
                                        std::max(start_rect.bottom(), end_rect.bottom())));
    const QRect selected_pixels(qRound(selected_logical.x() * caret_x_scale),
                                qRound(selected_logical.y() * caret_y_scale),
                                std::max(1, qRound(selected_logical.width() * caret_x_scale)),
                                std::max(1, qRound(selected_logical.height() * caret_y_scale)));
    int changed_pixels{};
    const QRect compared = selected_pixels.intersected(caret.rect()).intersected(selection.rect());
    for (int y = compared.top(); y <= compared.bottom(); ++y) {
      for (int x = compared.left(); x <= compared.right(); ++x) {
        if (caret.pixel(x, y) != selection.pixel(x, y)) ++changed_pixels;
      }
    }
    evidence.control_a_highlight = selected && selected_cursor.hasSelection() &&
        changed_pixels >= std::max(12, qRound(compared.width() * compared.height() * 0.20)) &&
        contains_visible_warm_edge(selection, compared, 0.12);
    (void)editor.text.cancel_text_edit();
    canvas.submit_scene(); canvas.update_overlays();
  }
  return evidence;
}

}  // namespace vecto::ui::windows
