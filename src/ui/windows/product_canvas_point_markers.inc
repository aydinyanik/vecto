  {
    const auto owner=point_cloud_tool_active_?editor_.session.selection().primary.value_or(core::Uuid{}):core::Uuid{};
    const bool previewing=point_cloud_gesture_&&!point_cloud_gesture_->radius_adjustment;
    const auto preview_generation=previewing?point_cloud_gesture_->preview_generation:0;
    const auto revision=(editor_.session.document().mutation_revision()+editor_.frame.scene().generation)*2+(point_cloud_tool_active_?1:0);
    if(point_cloud_overlay_cache_.owner!=owner||point_cloud_overlay_cache_.document_revision!=revision||
       point_cloud_overlay_cache_.preview_generation!=preview_generation||point_cloud_overlay_cache_.previewing!=previewing) {
      auto markers=std::make_shared<std::vector<renderer::PointCloudOverlayPoint>>();
      const auto& displayed = editor_.session.displayed_document();
      const auto append=[&](const core::PointSourceIntent& cloud) {
        if(!cloud.enabled||!canvas_visible(displayed,cloud.id))return;
        const auto world=displayed.world_matrix(cloud.id);if(!world)return;
        const auto evaluated=editor_.frame.scene().point_sources.find(cloud.id);
        const auto* manual=editor_.session.document().find_point_cloud(cloud.id);
        const bool painting=manual&&point_cloud_tool_active_&&owner==cloud.id;
        const bool preview=previewing&&point_cloud_gesture_->baseline.id==cloud.id;
        const std::vector<core::PointCloudPoint> empty;
        // A fluid tag publishes its particles as the cloud's points and its Display
        // setting shows them; markers return only while painting the seed points.
        const auto* fluid=displayed.physics.fluid(cloud.id);
        const bool simulated=fluid&&fluid->enabled;
        const auto& points=preview?point_cloud_gesture_->preview_points:painting?manual->points:
            simulated?empty:
            evaluated!=editor_.frame.scene().point_sources.end()?evaluated->second->points:empty;
        markers->reserve(markers->size()+points.size());
        auto base=cloud.display_color;base.alpha*=cloud.opacity;
        for(const auto& point:points) {
          const auto matrix=core::compose(*world,core::point_matrix(point));
          renderer::PointCloudOverlayPoint marker;
          marker.world={matrix.tx,matrix.ty};marker.direction_world={matrix.tx+matrix.a,matrix.ty+matrix.b};
          if (core::perspective_ancestor(displayed, cloud.id, core::PerspectiveRole::plane)) {
            const auto mapping = core::perspective_object_mapping(displayed, cloud.id);
            const auto position = mapping ? mapping->map(point.position) : std::nullopt;
            const auto direction = mapping ? mapping->differential(point.position,
                core::Point{core::point_matrix(point).a, core::point_matrix(point).b}) : std::nullopt;
            if (!position || !direction || !mapping->in_front(point.position)) continue;
            marker.world = *position;
            marker.direction_world = {position->x + direction->x, position->y + direction->y};
          }
          marker.value=point.value;marker.color=core::point_display_color(base,point);marker.size=cloud.display_size;
          marker.scale={std::hypot(matrix.a,matrix.b),std::hypot(matrix.c,matrix.d)};
          marker.show_orientation=cloud.show_orientation;markers->push_back(std::move(marker));
        }
      };
      for(const auto& cloud:displayed.point_clouds())append(cloud);
      for(const auto& cloud:displayed.point_generators())append(cloud);
      for (const auto& item : editor_.frame.scene().items) {
        if (!item.paint_visible || !item.path || !core::path_has_only_points(*item.path)) continue;
        for (const auto& element : item.path->elements) {
          renderer::PointCloudOverlayPoint marker;
          marker.world = core::transform_point(item.world_matrix, element.points[0]);
          marker.color = {80, 190, 220, 255};
          marker.value = 1.0;
          marker.size = 5.0;
          markers->push_back(marker);
        }
      }
      point_cloud_overlay_cache_={owner,revision,preview_generation,previewing,std::move(markers)};
    }
    overlay.point_cloud_points=point_cloud_overlay_cache_.points;
    overlay.show_point_cloud=overlay.point_cloud_points&&!overlay.point_cloud_points->empty();
  }
