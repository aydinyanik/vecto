// Qt screen coordinates are logical on Linux. Convert to physical only at the
// registered renderer readback boundary (including mixed-DPI displays).
CanvasColorSample sample_canvas_color(ScreenPoint point, WId ignored_overlay = 0);
CanvasColorSample sample_screen_color(ScreenCaptureHandle, ScreenPoint point,
                                              WId ignored_overlay = 0);
