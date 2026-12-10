  // Weighted Rig Binding weights under the bones.
  draw_rig_weight_overlay(canvas, projection, overlay.rig_weights, device_scale);
  if (overlay.rig_mirror_brush.size() > 1) {
    SkPathBuilder ring;
    for (std::size_t index = 0; index < overlay.rig_mirror_brush.size(); ++index) {
      const auto p = projection.world_to_physical(overlay.rig_mirror_brush[index]);
      if (index == 0) ring.moveTo(float(p.x), float(p.y));
      else ring.lineTo(float(p.x), float(p.y));
    }
    const auto path = ring.detach();
    SkPaint outline;
    outline.setAntiAlias(true);
    outline.setStyle(SkPaint::kStroke_Style);
    outline.setStrokeWidth(2.0f * static_cast<float>(device_scale));
    outline.setColor(SkColorSetARGB(140, 0, 0, 0));
    canvas.drawPath(path, outline);
    outline.setStrokeWidth(1.0f * static_cast<float>(device_scale));
    outline.setColor(SkColorSetARGB(230, 230, 120, 255));
    canvas.drawPath(path, outline);
  }
  // Character chains of non-Bone parts: a line through the pivots with a dot at each, in the chain's colour.
  for (const auto& chain : overlay.character_chains) {
    const float scale = static_cast<float>(device_scale);
    SkPaint line;
    line.setAntiAlias(true);
    line.setStyle(SkPaint::kStroke_Style);
    line.setStrokeCap(SkPaint::kRound_Cap);
    line.setStrokeJoin(SkPaint::kRound_Join);
    SkPathBuilder through;
    for (std::size_t index = 0; index < chain.pivots.size(); ++index) {
      const auto p = projection.world_to_physical(chain.pivots[index]);
      if (index == 0) through.moveTo(float(p.x), float(p.y));
      else through.lineTo(float(p.x), float(p.y));
    }
    const auto path = through.detach();
    line.setStrokeWidth((chain.emphasized ? 5.0f : 3.5f) * scale);
    line.setColor(SkColorSetARGB(120, 0, 0, 0));
    canvas.drawPath(path, line);
    line.setStrokeWidth((chain.emphasized ? 3.0f : 1.75f) * scale);
    line.setColor(SkColorSetA(SkColor(chain.color), chain.emphasized ? 255 : 220));
    canvas.drawPath(path, line);
    SkPaint dot;
    dot.setAntiAlias(true);
    dot.setColor(SkColorSetA(SkColor(chain.color), 255));
    for (const auto& pivot : chain.pivots) {
      const auto p = projection.world_to_physical(pivot);
      canvas.drawCircle(float(p.x), float(p.y), (chain.emphasized ? 5.0f : 3.5f) * scale, dot);
    }
  }
  if (!overlay.bones.empty() || !overlay.rig_targets.empty() || !overlay.rig_links.empty() || overlay.rig_mirror_line) {
    const float scale = static_cast<float>(device_scale);
    SkPaint stroke; stroke.setAntiAlias(true); stroke.setStyle(SkPaint::kStroke_Style);
    SkPaint fill; fill.setAntiAlias(true);
    if (overlay.rig_mirror_line) {
      const auto a = projection.world_to_physical((*overlay.rig_mirror_line)[0]);
      const auto b = projection.world_to_physical((*overlay.rig_mirror_line)[1]);
      const float dash[]{8 * scale, 5 * scale};
      stroke.setStrokeWidth(1.0f * scale);
      stroke.setColor(SkColorSetARGB(110, 0, 0, 0));
      canvas.drawLine(float(a.x) + scale, float(a.y) + scale, float(b.x) + scale, float(b.y) + scale, stroke);
      stroke.setPathEffect(SkDashPathEffect::Make(dash, 0));
      stroke.setColor(SkColorSetARGB(220, 230, 120, 255));
      canvas.drawLine(float(a.x), float(a.y), float(b.x), float(b.y), stroke);
      stroke.setPathEffect(nullptr);
    }
    for (const auto& link : overlay.rig_links) {
      const auto a = projection.world_to_physical(link.from), b = projection.world_to_physical(link.to);
      stroke.setStrokeWidth(1.25f * scale);
      stroke.setColor(link.reached ? SkColorSetARGB(170, 120, 200, 255) : SkColorSetARGB(235, 245, 95, 80));
      const float dash[]{4 * scale, 3 * scale};
      stroke.setPathEffect(SkDashPathEffect::Make(dash, 0));
      canvas.drawLine(float(a.x), float(a.y), float(b.x), float(b.y), stroke);
      stroke.setPathEffect(nullptr);
    }
    for (const auto& bone : overlay.bones) {
      const auto a = projection.world_to_physical(bone.pivot), b = projection.world_to_physical(bone.tip);
      const double dx = b.x - a.x, dy = b.y - a.y, length = std::hypot(dx, dy);
      const SkColor body = bone.selected ? SkColorSetARGB(235, 255, 190, 80)
          : bone.tint ? SkColorSetA(SkColor(bone.tint), 235)
          : bone.solved ? SkColorSetARGB(215, 120, 200, 255) : SkColorSetARGB(215, 205, 210, 220);
      const float ring = std::max(3.5f * scale, float(std::min(length * 0.08, 9.0 * device_scale)));
      if (length > 1) {
        // Kite: widest at 15% of the length, tapering to the tip.
        const double ux = dx / length, uy = dy / length, half = std::min(length * 0.1, 14.0 * device_scale);
        const double mx = a.x + dx * 0.15, my = a.y + dy * 0.15;
        SkPathBuilder kite;
        kite.moveTo(float(a.x + ux * ring), float(a.y + uy * ring));
        kite.lineTo(float(mx - uy * half), float(my + ux * half));
        kite.lineTo(float(b.x), float(b.y));
        kite.lineTo(float(mx + uy * half), float(my - ux * half));
        kite.close();
        const auto path = kite.detach();
        // The Character section's active chain: a stronger fill and a wider outline.
        fill.setColor(SkColorSetA(body, bone.emphasized ? 150 : 70)); canvas.drawPath(path, fill);
        stroke.setColor(body);
        stroke.setStrokeWidth((bone.emphasized ? 2.5f : bone.selected ? 1.75f : 1.25f) * scale);
        canvas.drawPath(path, stroke);
        if (bone.tip_active) {
          // The grabbable tip end turns into a solid orange triangle (the kite's end).
          const double back = std::min(kBoneTipGripFar * device_scale, length * 0.35);
          const double width = std::max(half * back / (length * 0.85), 5.0 * device_scale);
          SkPathBuilder end;
          end.moveTo(float(b.x), float(b.y));
          end.lineTo(float(b.x - ux * back - uy * width), float(b.y - uy * back + ux * width));
          end.lineTo(float(b.x - ux * back + uy * width), float(b.y - uy * back - ux * width));
          end.close();
          fill.setColor(SkColorSetARGB(255, 255, 140, 40)); canvas.drawPath(end.detach(), fill);
        }
      }
      stroke.setColor(body); stroke.setStrokeWidth((bone.selected ? 1.75f : 1.25f) * scale);
      canvas.drawCircle(float(a.x), float(a.y), ring, stroke);
    }
    for (const auto& target : overlay.rig_targets) {
      const auto p = projection.world_to_physical(target.at);
      const float r = (target.selected ? 8.0f : 6.5f) * scale;
      stroke.setStrokeWidth((target.selected ? 2.0f : 1.4f) * scale);
      stroke.setColor(target.selected ? SkColorSetARGB(245, 255, 190, 80)
          : target.bend ? SkColorSetARGB(235, 190, 140, 255) : SkColorSetARGB(235, 110, 225, 150));
      if (target.bend) {
        SkPathBuilder diamond;
        diamond.moveTo(float(p.x), float(p.y) - r); diamond.lineTo(float(p.x) + r, float(p.y));
        diamond.lineTo(float(p.x), float(p.y) + r); diamond.lineTo(float(p.x) - r, float(p.y)); diamond.close();
        canvas.drawPath(diamond.detach(), stroke);
      } else {
        canvas.drawCircle(float(p.x), float(p.y), r, stroke);
      }
      canvas.drawLine(float(p.x) - r * 1.5f, float(p.y), float(p.x) + r * 1.5f, float(p.y), stroke);
      canvas.drawLine(float(p.x), float(p.y) - r * 1.5f, float(p.x), float(p.y) + r * 1.5f, stroke);
    }
  }
  // Setup Mode joints: the Setup Mode cyan, fixed in every theme like the canvas border.
  for (const auto& joint : overlay.rig_joints) {
    const auto p = projection.world_to_physical(joint.at);
    const float scale = static_cast<float>(device_scale), r = (joint.active ? 6.0f : 4.5f) * scale;
    SkPaint dot; dot.setAntiAlias(true);
    // Hovered or dragged, the joint turns the same orange as a grabbed free tip.
    dot.setColor(joint.active || joint.hovered ? SkColorSetARGB(255, 255, 140, 40) : SkColorSetARGB(240, 127, 214, 242));
    canvas.drawCircle(float(p.x), float(p.y), r, dot);
    dot.setStyle(SkPaint::kStroke_Style); dot.setStrokeWidth(1.25f * scale); dot.setColor(SkColorSetARGB(220, 16, 40, 52));
    canvas.drawCircle(float(p.x), float(p.y), r, dot);
  }
  for (const auto& label : overlay.labels) {
    if (!label.image) continue;
    // Labels are screen chrome: upright, offset in screen pixels, also in a turned view.
    const auto p = projection.world_to_physical(label.at);
    const auto at = canvas.getTotalMatrix().mapPoint({float(p.x), float(p.y)});
    SkAutoCanvasRestore upright(&canvas, true);
    canvas.resetMatrix();
    label.image->draw(canvas, std::round(float(at.x() + label.offset.x * device_scale)),
                      std::round(float(at.y() + label.offset.y * device_scale)));
  }
