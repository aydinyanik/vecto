#include "product_canvas.hpp"
#include "vecto/core/creation_commands.hpp"
#include "vecto/core/published_frame.hpp"
#include "vecto/core/property_commands.hpp"
#include "vecto/core/text_commands.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "attribute_help.hpp"
#include "searchable_menu.hpp"
#include "../system_cursor.hpp"

#ifdef VECTO_HAS_PHYSICS
#include "physics_menu.hpp"
#endif

namespace vecto::ui::windows {

void ProductCanvas::configure_artistic_text_editor_handles() {
  text_editor_->set_handle_drag_callbacks(
      [this](QPointF global) {
        return begin_artistic_text_handle_drag(mapFromGlobal(global.toPoint()));
      },
      [this](QPointF global) {
        update_artistic_text_handle_drag(mapFromGlobal(global.toPoint()));
      },
      [this](QPointF global) {
        finish_artistic_text_handle_drag(mapFromGlobal(global.toPoint()));
        text_editor_->setFocus(Qt::OtherFocusReason);
      },
      [this](std::optional<QPointF> global) {
        update_artistic_text_handle_hover(global
            ? std::optional<QPointF>{mapFromGlobal(global->toPoint())}
            : std::nullopt);
        text_editor_->viewport()->setCursor(system_cursor(artistic_text_hovered_handle_
            ? Qt::PointingHandCursor : Qt::IBeamCursor));
      });
}

void ProductCanvas::update_artistic_text_handle_hover(
    std::optional<QPointF> view) {
  std::optional<bool> hovered_handle;
  bool hovered_object{};
  if (view && artistic_text_tool_active_ && editor_.session.selection().primary) {
    const auto handles = artistic_text_handle_layout();
    if (handles.valid) {
      const double start_distance = QLineF(
          *view, view_point_for_world(handles.start)).length();
      const double end_distance = QLineF(
          *view, view_point_for_world(handles.end)).length();
      if (std::min(start_distance, end_distance) <= 22.0)
        hovered_handle = start_distance <= end_distance;
      const auto object = editable_text_at(*view);
      hovered_object = object && object == editor_.session.selection().primary;
    }
  }
  if (hovered_handle == artistic_text_hovered_handle_ &&
      hovered_object == artistic_text_object_hovered_)
    return;
  artistic_text_hovered_handle_ = hovered_handle;
  artistic_text_object_hovered_ = hovered_object;
  if (hovered_handle) setCursor(system_cursor(Qt::PointingHandCursor));
  submit_scene();
}

core::ActionResult ProductCanvas::extend_artistic_text_end_to_fit() {
  if (!editor_.session.text_edit()) return {true, {}};
  const auto owner = editor_.session.text_edit()->owner;
  const auto* text = editor_.session.displayed_document().find_text(owner);
  if (!text || !text->path_binding || text->content.empty()) return {true, {}};
  const auto text_item = std::ranges::find(
      editor_.frame.scene().items, owner, &core::DrawItem::source);
  if (text_item == editor_.frame.scene().items.end() ||
      !text_item->text_layout) return {true, {}};
  double text_width{};
  for (const auto& line : text_item->text_layout->lines)
    text_width = std::max(text_width, line.width);
  text_width += text->size * 0.25;

  const auto& binding = *text->path_binding;
  const auto source_item = std::ranges::find_if(
      editor_.frame.scene().items, [&](const core::DrawItem& item) {
        const core::Uuid source = item.source.text().empty()
            ? item.owner : item.source;
        return source == binding.path && item.path;
      });
  const auto text_world = editor_.session.displayed_document().world_matrix(owner);
  const auto text_inverse = text_world ? core::inverse(*text_world)
                                       : std::nullopt;
  if (source_item == editor_.frame.scene().items.end() || !text_inverse)
    return {true, {}};
  const auto& flat_source = source_item->perspective_source_item
      ? *source_item->perspective_source_item : *source_item;
  const auto local_path = core::transform_canonical_path(
      flat_source.path, core::compose(*text_inverse, flat_source.world_matrix));
  const auto table = vecto::geometry::build_arc_length_table(
      *local_path, core::EvaluationQuality::preview);
  const auto* authored = editor_.session.document().find_path(binding.path);
  const std::size_t contour = authored
      ? static_cast<std::size_t>(std::ranges::count_if(
            authored->contours.begin(),
            authored->contours.begin() +
                static_cast<std::ptrdiff_t>(binding.contour),
            [](const core::PathContourIntent& candidate) {
              return !candidate.anchors.empty();
            }))
      : binding.contour;
  if (contour >= table.contours.size() ||
      table.contours[contour].length <= 1.0e-9)
    return {true, {}};
  const auto& curve = table.contours[contour];
  double available = binding.end - binding.start;
  if (available <= 0.0) available += 1.0;
  if (text_width <= available * curve.length + 1.0e-6)
    return {true, {}};

  double required = text_width / curve.length;
  if (curve.closed) required = std::min(required, 1.0 - 1.0e-6);
  double next_start = binding.start;
  double next_end = binding.end;
  if (!binding.flip_direction) {
    next_end = binding.start + required;
    if (curve.closed && next_end > 1.0) next_end -= 1.0;
    else next_end = std::min(next_end, 1.0);
  } else {
    next_start = binding.end - required;
    if (curve.closed && next_start < 0.0) next_start += 1.0;
    else next_start = std::max(next_start, 0.0);
  }
  if (std::abs(next_start - binding.start) <= 1.0e-9 &&
      std::abs(next_end - binding.end) <= 1.0e-9)
    return {true, {}};
  return editor_.creation.update_artistic_text_range(
      owner, next_start, next_end, binding.flip_direction,
      binding.contour);
}

bool ProductCanvas::handle_artistic_text_press(QPointF view) {
  if (!artistic_text_tool_active_) return false;
  // Bookends can sit outside the native text editor overlay, especially while
  // the text is empty. Give them first refusal even during the live edit.
  if (begin_artistic_text_handle_drag(view)) return true;
  if (editor_.session.text_edit()) return false;
  if (begin_text_edit_at(view)) return true;
  const auto hit = artistic_text_path_at(view);
  if (!hit) {
    status_changed_(QStringLiteral(
        "Artistic Text · click a Curve, Rectangle, or parametric shape"));
    return true;
  }
  const auto created = editor_.creation.create_artistic_text(
      hit->path, hit->contour, hit->normalized);
  if (!created.ok) {
    failed_(QString::fromStdString(created.message));
    return true;
  }
  const auto owner = editor_.session.selection().primary;
  const auto* text = owner ? editor_.session.document().find_text(*owner) : nullptr;
  if (!owner || !text || !text->path_binding) {
    (void)editor_.text.cancel_text_edit();
    failed_(QStringLiteral("Artistic Text creation did not retain its curve range"));
    return true;
  }
  snapping_.rebuild(editor_.session.displayed_document(), editor_.frame.scene());
  active_snap_.reset();
  // Creation is a press-drag-release range gesture. A click keeps the useful
  // default span; movement places the opposite semantic bookend directly.
  artistic_text_handle_drag_ = ArtisticTextHandleDrag{
      *owner, false, true, true, false, text->path_binding->start,
      text->path_binding->end, text->path_binding->contour,
      text->path_binding->normal_offset,
      text->path_binding->flip_direction, hit->normalized, view};
  text_editor_->hide();
  submit_scene_and_overlays();
  changed_();
  return true;
}

std::optional<ProductCanvas::ArtisticTextPathHit> ProductCanvas::artistic_text_path_at(
    QPointF view, std::optional<core::Uuid> only_path) const {
  const auto projection = current_projection();
  std::optional<ArtisticTextPathHit> best;
  double best_distance = only_path
      ? std::numeric_limits<double>::infinity() : 14.0;
  for (auto item = editor_.frame.scene().items.rbegin();
       item != editor_.frame.scene().items.rend(); ++item) {
    if (!item->path) continue;
    const core::Uuid source_id = item->source.text().empty()
        ? item->owner : item->source;
    if ((item->owner != source_id && !item->perspective_source_path) ||
        (only_path && source_id != *only_path))
      continue;
    const auto* path = editor_.session.document().find_path(source_id);
    const bool parametric = editor_.session.document().find_primitive(source_id);
    if (!path && !parametric) continue;
    const auto curve = item->perspective_source_path ? item->perspective_source_path : item->path;
    const auto mapping = item->perspective_source_to_world.value_or(core::projective(item->world_matrix));
    const auto table = vecto::geometry::build_arc_length_table(
        *curve, core::EvaluationQuality::interactive);
    const std::size_t contour_count = parametric
        ? std::min<std::size_t>(1, table.contours.size())
        : table.contours.size();
    for (std::size_t contour = 0; contour < contour_count; ++contour) {
      if (table.contours[contour].length <= 1.0e-9) continue;
      const std::size_t samples = std::clamp<std::size_t>(
          table.contours[contour].segments.size() * 24, 48, 512);
      const auto to_view = [&](double normalized) {
        const auto coordinate = vecto::geometry::path_coordinate_at(
            table, contour, normalized);
        const auto world = mapping.map(coordinate.point).value_or(core::Point{});
        const auto projected = projection.world_to_view(world);
        return QPointF{projected.x, projected.y};
      };
      QPointF previous = to_view(0.0);
      for (std::size_t sample = 1; sample <= samples; ++sample) {
        const QPointF current = to_view(
            static_cast<double>(sample) / static_cast<double>(samples));
        const QPointF edge = current - previous;
        const double length_squared = QPointF::dotProduct(edge, edge);
        const double along = length_squared > 1.0e-12
            ? std::clamp(QPointF::dotProduct(view - previous, edge) /
                             length_squared,
                         0.0, 1.0)
            : 0.0;
        const QPointF nearest = previous + edge * along;
        const QPointF delta = nearest - view;
        const double distance = std::hypot(delta.x(), delta.y());
        if (distance <= best_distance) {
          std::size_t authored_contour = contour;
          if (path) {
            std::size_t evaluated{};
            authored_contour = path->contours.size();
            for (std::size_t index = 0; index < path->contours.size(); ++index) {
              if (path->contours[index].anchors.empty()) continue;
              if (evaluated++ == contour) { authored_contour = index; break; }
            }
            if (authored_contour >= path->contours.size()) {
              previous = current;
              continue;
            }
          }
          best_distance = distance;
          const double normalized =
              (static_cast<double>(sample - 1) + along) /
              static_cast<double>(samples);
          const auto local_tangent = vecto::geometry::path_tangent_at(
              table, contour, normalized);
          const auto at = vecto::geometry::path_coordinate_at(table, contour, normalized).point;
          auto world_tangent = mapping.differential(at, local_tangent).value_or(core::Point{});
          const double tangent_length =
              std::hypot(world_tangent.x, world_tangent.y);
          if (tangent_length > 1.0e-9) {
            world_tangent.x /= tangent_length;
            world_tangent.y /= tangent_length;
          }
          best = ArtisticTextPathHit{
              source_id, authored_contour, normalized, world_tangent,
              table.contours[contour].closed};
        }
        previous = current;
      }
    }
  }
  return best;
}

ProductCanvas::ArtisticTextHandleLayout ProductCanvas::artistic_text_handle_layout() const {
  ArtisticTextHandleLayout result;
  if (!editor_.session.selection().primary ||
      editor_.session.selection().ordered.size() != 1) return result;
  const auto* text = editor_.session.displayed_document().find_text(
      *editor_.session.selection().primary);
  if (!text || !text->path_binding) return result;
  const auto& binding = *text->path_binding;
  const auto source_item = std::ranges::find_if(
      editor_.frame.scene().items,
      [&](const core::DrawItem& item) {
        const core::Uuid source_id = item.source.text().empty()
            ? item.owner : item.source;
        return source_id == binding.path && item.path;
      });
  const auto text_world = editor_.session.displayed_document().world_matrix(text->id);
  const auto text_inverse = text_world ? core::inverse(*text_world)
                                       : std::nullopt;
  if (source_item == editor_.frame.scene().items.end() ||
      !text_world || !text_inverse) return result;
  const auto& flat_source = source_item->perspective_source_item
      ? *source_item->perspective_source_item : *source_item;
  auto local_path = core::transform_canonical_path(
      flat_source.path, core::compose(*text_inverse, flat_source.world_matrix));
  const auto projection = core::perspective_object_mapping(editor_.session.displayed_document(), text->id);
  if (!projection) return result;
  const auto table = vecto::geometry::build_arc_length_table(
      *local_path, core::EvaluationQuality::preview);
  const auto* path = editor_.session.document().find_path(binding.path);
  const std::size_t evaluated_contour = path
      ? static_cast<std::size_t>(std::ranges::count_if(
            path->contours.begin(),
            path->contours.begin() + static_cast<std::ptrdiff_t>(binding.contour),
            [](const core::PathContourIntent& value) {
              return !value.anchors.empty();
            }))
      : binding.contour;
  if (evaluated_contour >= table.contours.size() ||
      table.contours[evaluated_contour].length <= 1.0e-9) return result;
  const auto local_tangent = [&](double u) {
    auto tangent = vecto::geometry::path_tangent_at(
        table, evaluated_contour, u);
    if (binding.flip_direction) tangent = {-tangent.x, -tangent.y};
    return tangent;
  };
  const auto local_point = [&](double u, bool offset) {
    const auto coordinate = vecto::geometry::path_coordinate_at(
        table, evaluated_contour, u);
    const auto tangent = local_tangent(u);
    const core::Point normal{-tangent.y, tangent.x};
    const double amount = offset ? binding.normal_offset : 0.0;
    return core::Point{coordinate.point.x + normal.x * amount,
                       coordinate.point.y + normal.y * amount};
  };
  const auto world_tangent = [&](double u) {
    const auto local = local_tangent(u);
    auto tangent = projection->differential(local_point(u, true), local).value_or(core::Point{});
    const double length = std::hypot(tangent.x, tangent.y);
    return length > 1.0e-9
        ? core::Point{tangent.x / length, tangent.y / length}
        : core::Point{1.0, 0.0};
  };
  const double start_u = binding.flip_direction ? binding.end : binding.start;
  const double end_u = binding.flip_direction ? binding.start : binding.end;
  const auto start_curve = projection->map(local_point(start_u, false));
  const auto end_curve = projection->map(local_point(end_u, false));
  const auto start = projection->map(local_point(start_u, true));
  const auto end = projection->map(local_point(end_u, true));
  if (!start_curve || !end_curve || !start || !end) return result;
  result.start_curve = *start_curve; result.end_curve = *end_curve;
  result.start = *start; result.end = *end;
  result.start_tangent = world_tangent(start_u);
  result.end_tangent = world_tangent(end_u);
  auto interval = std::make_shared<const core::CanonicalPath>(
      vecto::geometry::path_interval(table, evaluated_contour,
                                     binding.start, binding.end));
  result.guide = source_item->perspective_source_path
      ? core::project_perspective_path(interval, *projection)
      : core::transform_canonical_path(interval, *text_world);
  result.valid = true;
  return result;
}

bool ProductCanvas::begin_artistic_text_handle_drag(QPointF view) {
  if (!artistic_text_tool_active_ || !editor_.session.selection().primary) return false;
  const auto layout = artistic_text_handle_layout();
  if (!layout.valid) return false;
  const auto projection = current_projection();
  const auto to_view = [&](core::Point point) {
    const auto value = projection.world_to_view(point);
    return QPointF{value.x, value.y};
  };
  // Keep the precise triangular visual while providing a forgiving 44 px
  // interaction target suitable for high-DPI displays and pen input.
  const bool start = QRectF(to_view(layout.start) - QPointF(22.0, 22.0),
                            QSizeF(44.0, 44.0)).contains(view);
  const bool end = QRectF(to_view(layout.end) - QPointF(22.0, 22.0),
                          QSizeF(44.0, 44.0)).contains(view);
  if (!start && !end) return false;
  const auto owner = *editor_.session.selection().primary;
  const auto* text = editor_.session.displayed_document().find_text(owner);
  if (!text || !text->path_binding) return false;
  const bool inside_text_edit = editor_.session.text_edit() &&
      editor_.session.text_edit()->owner == owner;
  if (!editor_.session.begin_transaction(start ? "Move Artistic Text Start"
                                           : "Move Artistic Text End").ok)
    return false;
  snapping_.rebuild(editor_.session.displayed_document(), editor_.frame.scene());
  active_snap_.reset();
  artistic_text_handle_drag_ = ArtisticTextHandleDrag{
      owner, start, inside_text_edit, false, false,
      text->path_binding->start, text->path_binding->end,
      text->path_binding->contour, text->path_binding->normal_offset,
      text->path_binding->flip_direction, 0.0, view};
  return true;
}

void ProductCanvas::update_artistic_text_handle_drag(QPointF view) {
  if (!artistic_text_handle_drag_) return;
  const auto projection = current_projection();
  const auto snapped = snap_handle_world(
      projection.view_to_world({view.x(), view.y()}),
      QGuiApplication::keyboardModifiers(), artistic_text_handle_drag_->owner);
  const auto projected = projection.world_to_view(snapped);
  view = {projected.x, projected.y};
  const auto* text = editor_.session.displayed_document().find_text(
      artistic_text_handle_drag_->owner);
  const auto hit = text && text->path_binding
      ? artistic_text_path_at(view, text->path_binding->path)
      : std::nullopt;
  if (!hit || !text || !text->path_binding ||
      hit->path != text->path_binding->path) return;
  if (artistic_text_handle_drag_->initial_creation) {
    if (QLineF(artistic_text_handle_drag_->press_view, view).length() < 4.0)
      return;
    artistic_text_handle_drag_->moved = true;
    const double anchor = artistic_text_handle_drag_->creation_anchor;
    double delta = hit->normalized - anchor;
    if (hit->closed) {
      if (delta > 0.5) delta -= 1.0;
      else if (delta < -0.5) delta += 1.0;
    }
    if (std::abs(delta) <= 1.0e-6) return;
    const bool reverse = delta < 0.0;
    const double start = reverse ? hit->normalized : anchor;
    const double end = reverse ? anchor : hit->normalized;
    const auto result = editor_.creation.update_artistic_text_range(
        text->id, start, end, reverse, hit->contour, 0.0);
    if (!result.ok) failed_(QString::fromStdString(result.message));
    else { notify_value_preview(); }
    return;
  }

  bool next_flip = text->path_binding->flip_direction;
  if (hit->contour != text->path_binding->contour) {
    const auto handles = artistic_text_handle_layout();
    const core::Point desired = artistic_text_handle_drag_->start
        ? handles.start_tangent : handles.end_tangent;
    next_flip = desired.x * hit->world_tangent.x +
                    desired.y * hit->world_tangent.y < 0.0;
  }
  const bool property_start =
      artistic_text_handle_drag_->start != next_flip;
  double value = hit->normalized;
  if (!hit->closed) {
    if (property_start)
      value = std::min(value, text->path_binding->end - 1.0e-6);
    else
      value = std::max(value, text->path_binding->start + 1.0e-6);
  }
  const double next_start = property_start ? value
                                           : text->path_binding->start;
  const double next_end = property_start ? text->path_binding->end : value;
  if (std::abs(next_start - next_end) <= 1.0e-6) return;

  core::ActionResult result;
  if (artistic_text_handle_drag_->inside_text_edit) {
    result = editor_.creation.update_artistic_text_range(
        text->id, next_start, next_end, next_flip, hit->contour);
  } else {
    std::vector<core::PropertyEdit> edits{{
        std::string(property_start ? core::kTextPathStart
                                   : core::kTextPathEnd), value}};
    if (hit->contour != text->path_binding->contour)
      edits.push_back({std::string(core::kTextPathContour),
                       static_cast<double>(hit->contour)});
    if (next_flip != text->path_binding->flip_direction)
      edits.push_back({std::string(core::kTextPathFlipDirection), next_flip});
    result = editor_.properties.stream_properties(edits);
  }
  if (!result.ok) failed_(QString::fromStdString(result.message));
  else {
    if (editor_.session.text_edit()) sync_text_overlay();
    notify_value_preview();
  }
}

void ProductCanvas::finish_artistic_text_handle_drag(QPointF view) {
  if (!artistic_text_handle_drag_) return;
  update_artistic_text_handle_drag(view);
  active_snap_.reset();
  const bool inside_text_edit = artistic_text_handle_drag_->inside_text_edit;
  const bool initial_creation =
      artistic_text_handle_drag_->initial_creation;
  artistic_text_handle_drag_.reset();
  if (!initial_creation) {
    const auto result = editor_.session.commit_transaction();
    if (!result.ok) failed_(QString::fromStdString(result.message));
  }
  submit_scene();
  if (inside_text_edit && editor_.session.text_edit()) {
    // Opening or refocusing the layered native editor is deferred until the
    // canvas release event has fully unwound and Windows has cleared capture.
    // This also preserves immediate typing after an empty-text bookend drag
    // whose press landed outside the editor overlay.
    QTimer::singleShot(0, this, [this, initial_creation] {
      if (!editor_.session.text_edit()) return;
      if (initial_creation) sync_text_overlay();
      text_editor_->activateWindow();
      text_editor_->raise();
      text_editor_->setFocus(Qt::OtherFocusReason);
    });
  }
  update_overlays(); changed_();
}

void ProductCanvas::cancel_artistic_text_handle_drag() {
  if (!artistic_text_handle_drag_) return;
  active_snap_.reset();
  const auto drag = *artistic_text_handle_drag_;
  artistic_text_handle_drag_.reset();
  if (drag.initial_creation) {
    (void)editor_.text.cancel_text_edit();
    text_editor_->hide();
  } else {
    (void)editor_.session.cancel_transaction();
  }
  submit_scene(); sync_text_overlay(); update_overlays(); changed_();
}

void ProductCanvas::populate_background_menu(QMenu& menu, QPointF view) {
  auto* search = add_menu_search(menu, QStringLiteral("canvasContextMenuSearch"),
      QStringLiteral("Search this menu…"), QStringLiteral("Search canvas context menu"));
  bind_attribute_help(search, QStringLiteral("canvas.context_menu_search"));
  const auto world = current_projection().view_to_world({view.x(), view.y()});
  const auto& boards = editor_.frame.scene().artboards;
  const auto clicked_board = std::ranges::find_if(boards,
      [&](const auto& board) {
        const auto inverse = core::inverse(core::affine_from(board.transform));
        if (!inverse) return false;
        const auto local = core::transform_point(*inverse, world);
        return local.x >= 0 && local.y >= 0 && local.x <= board.width && local.y <= board.height;
      });
  const bool on_board = clicked_board != boards.end();
  if (on_board) {
    // Directly below the search field: one swatch per Transparent Background choice.
    insert_transparency_swatch_row(menu, nullptr, transparency_background(), [this](auto value) {
        if (!editor_.session.set_transparency_background(value).ok) return;
        QSettings().setValue(QStringLiteral("view/transparencyBackground"),
                            QString::fromStdString(std::string(core::transparency_background_name(value))));
        update_overlays(); submit_scene(); changed_();
    });
  }
  if (creation_menu_) {
    menu.addMenu(creation_menu_);
    menu.addSeparator();
  }
  if (populate_selection_context_menu) populate_selection_context_menu(menu);
#ifdef VECTO_HAS_PHYSICS
  // Search can invoke a Physics command without opening its submenu first.
  if (auto* physics = dynamic_cast<PhysicsMenu*>(physics_menu_.data())) physics->refresh_context();
#endif
  if (!on_board) {
    auto* settings = menu.addMenu(QStringLiteral("Background"));
    for (const bool light : {false, true}) {
      auto* action = settings->addAction(light ? QStringLiteral("Lighter") : QStringLiteral("Darker"));
      action->setCheckable(true);
      action->setChecked(light_workspace_background_ == light);
      connect(action, &QAction::triggered, this, [this, light] {
        light_workspace_background_ = light;
        update_overlays(); submit_scene();
      });
    }
  }
  if (save_frame_image) {
    // The artboard under the cursor, else the active one, at the current frame.
    const auto board = on_board ? clicked_board->id : editor_.session.active_artboard_id();
    auto* save = menu.addAction(QStringLiteral("Save Image…"));
    save->setObjectName(QStringLiteral("CanvasSaveImage"));
    save->setToolTip(QStringLiteral("Save the artboard at the current frame as a PNG"));
    connect(save, &QAction::triggered, this, [this, board] { save_frame_image(board); });
  }
  menu.addSeparator();
}

}  // namespace vecto::ui::windows
