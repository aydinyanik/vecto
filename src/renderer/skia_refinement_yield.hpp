#pragma once

#include <atomic>
#include <memory>

class GrDirectContext;
class SkCanvas;
class SkPaint;

namespace vecto::renderer {

// A Final refinement of a still picture, interruptible by input.
//
// After an edit the canvas shows an Interactive/Preview picture and asks for Final half a second
// later. Recorded in one piece, a heavy effect stack's Final frame occupied the GPU for 0.4 s at
// 4K, and a press during it waited that long for its first frame (Qt's window flush waited on the
// GPU too). Within this scope the frame goes to the GPU a piece at a time: each effect stage
// submits the work recorded so far and waits for it while watching the input probe. Input (a
// press, a key, a drag move) abandons the frame; the caller then keeps the picture it showed and
// retries later. Without a probe (platforms that supply none) nothing waits or yields.
class RefinementYieldScope final {
 public:
  explicit RefinementYieldScope(GrDirectContext* context) noexcept;
  ~RefinementYieldScope();
  RefinementYieldScope(const RefinementYieldScope&) = delete;
  RefinementYieldScope& operator=(const RefinementYieldScope&) = delete;

  // Input arrived while the frame was being drawn: its picture is incomplete.
  [[nodiscard]] bool abandoned() const noexcept { return abandoned_; }
  // Pieces are submitted and waited for (an input probe is installed and there is a context).
  [[nodiscard]] bool yielding() const noexcept { return context_ != nullptr; }

 private:
  friend bool refinement_yield(const char* piece) noexcept;
  friend bool refinement_abandoned() noexcept;
  GrDirectContext* context_;
  RefinementYieldScope* previous_;
  std::shared_ptr<std::atomic<bool>> in_flight_;  // the last submitted piece's finished flag
  bool abandoned_{};
  int pieces_{};
};

// True when the user has input waiting for the UI thread (set by the UI layer, called there).
using RefinementInputProbe = bool (*)() noexcept;
void set_refinement_input_probe(RefinementInputProbe probe) noexcept;

// A piece boundary: inside a refinement scope, submits what is recorded and waits for the GPU
// until it finishes or input arrives. False once the frame is abandoned: skip the remaining work.
// Outside a scope, true at once.
[[nodiscard]] bool refinement_yield(const char* piece) noexcept;
// True once input abandoned the current refinement frame (false outside a scope).
[[nodiscard]] bool refinement_abandoned() noexcept;

// Fills `canvas` (a width x height raster) with `paint`. Inside a refinement scope it draws bands of
// about kRefinementBandPixels with a yield before each, so one heavy full-raster pass (a 13 MP Ink
// Lines pass took 160 ms on the GPU) cannot hold a press back; once input abandons the frame the
// remaining bands are not drawn. Exact for passes whose shader reads only its inputs. Elsewhere one
// drawPaint, as before.
inline constexpr long long kRefinementBandPixels = 2'000'000;
void draw_paint_in_bands(SkCanvas& canvas, const SkPaint& paint, int width, int height, const char* piece);

}  // namespace vecto::renderer
