// Retain complete evaluated artwork, independently of the object/tool that
// produced it. The existing effect cache owns the bounded, backend-local image.
// Camera translation and editor overlays are deliberately outside its key/input.
// Changing scenes already benefit from member caches. Admit a whole-board image
// on reuse rather than adding a disposable full-board pass to every edit.
struct RetainedArtworkIdentity { std::weak_ptr<const std::uint8_t> previous; };
auto& previous_artwork_identity = detail::render_caches().get<RetainedArtworkIdentity>().previous;
const bool reused_artwork = scene.paint_identity && previous_artwork_identity.lock() == scene.paint_identity;
if (scene.paint_identity) previous_artwork_identity = scene.paint_identity;
const auto draw_retained_artwork = [&](SkCanvas& destination,
    const core::EvaluatedArtboard& board, const std::function<void(SkCanvas&)>& draw_input) {
  // Pixel Preview draws its board from one export frame; nothing to retain.
  if (canvas_overlay && canvas_overlay->pixel_preview) return false;
  if (!reused_artwork || output_projection || !allow_halftone_batch || !scene.paint_identity ||
      (!full_redraw && (planned || !dirty_item_indices.empty())) || board.color.alpha < 1.0)
    return false;
  // An opaque artboard is a self-contained compositing boundary: even nested
  // Multiply/pass-through groups see the same backdrop when rendered offscreen.
  // Transparent boards and Erase retain direct backdrop compositing.
  const auto erases_backdrop = [](const auto& entries) {
    return std::ranges::any_of(entries, [](const auto& entry) { return entry.blend_mode == core::BlendMode::erase; });
  };
  if (erases_backdrop(scene.paint_scopes)) return false;
  std::size_t elements{}, items{};
  for (const auto& item : scene.items) {
    if (item.artboard_owner != board.id) continue;
    if (item.stale || item.image_pending) return false;
    if (!item.paint_visible) continue;
    if (erases_backdrop(item.composite_scopes) || erases_backdrop(item.appearance_layers) ||
        erases_backdrop(item.appearance_program)) return false;
    for (const auto& style : item.style_program) if (erases_backdrop(style.entries)) return false;
    ++items;
    if (item.path) elements += item.path->elements.size();
    if (item.text_paint_plan) for (const auto& batch : item.text_paint_plan->batches)
      if (batch.path) elements += batch.path->elements.size();
  }
  // Small scenes are cheaper to draw directly. Admission is evaluated-paint
  // complexity, never an Image Trace/Cloner/Blend/etc. allowlist.
  if (elements < 4096 && items < 256) return false;
  const auto device = destination.getLocalToDeviceAs3x3();
  const double scale = std::max(1.0e-3, double(std::max(
      std::hypot(device.getScaleX(), device.getSkewY()),
      std::hypot(device.getSkewX(), device.getScaleY()))));
  const auto paint_input = [&](SkCanvas& input) {
    const bool previous = retained_artwork_input;
    retained_artwork_input = true;
    draw_input(input);
    retained_artwork_input = previous;
  };
  const auto paint = [&](core::Rect bounds) {
    core::DrawItem input; input.owner = board.id; input.local_bounds = bounds;
    return detail::draw_live_effect_item(destination, input, core::EvaluationQuality::preview,
        metrics, true, paint_input, scene.paint_identity, scene.items.size() + scene.paint_scopes.size());
  };
  if (board.width * scale + 6 <= 4096 && board.height * scale + 6 <= 4096)
    return paint({0, 0, board.width, board.height});
  // At high zoom retain only visible, document-anchored 512px tiles. Pan changes
  // the visible tile set, never existing tile pixels. Two-pixel input gutters
  // are supplied by the effect renderer; hard core clips avoid double blending.
  const auto visible = destination.getLocalClipBounds();
  const double left = std::max(0.0, double(visible.left()));
  const double top = std::max(0.0, double(visible.top()));
  const double right = std::min(board.width, double(visible.right()));
  const double bottom = std::min(board.height, double(visible.bottom()));
  if (right <= left || bottom <= top) return true;
  const double step = 512.0 / scale;
  const auto first_x = std::int64_t(std::floor(left / step)), last_x = std::int64_t(std::ceil(right / step));
  const auto first_y = std::int64_t(std::floor(top / step)), last_y = std::int64_t(std::ceil(bottom / step));
  for (auto y = first_y; y < last_y; ++y) for (auto x = first_x; x < last_x; ++x) {
    const double x0 = x * step, y0 = y * step;
    const double x1 = std::min(board.width, (x + 1) * step), y1 = std::min(board.height, (y + 1) * step);
    destination.save();
    destination.clipRect(SkRect::MakeLTRB(static_cast<float>(x0), static_cast<float>(y0),
        static_cast<float>(x1), static_cast<float>(y1)));
    const bool painted = paint({x0, y0, x1 - x0, y1 - y0});
    destination.restore();
    if (!painted) return false;
  }
  return true;
};
