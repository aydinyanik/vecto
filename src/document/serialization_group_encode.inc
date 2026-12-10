  for (const auto& group : document.groups_) {
    write_common(group.camera ? "camera" : group.composition ? "artboard-instance" : group.layout ? "layout" : group.filter_layer ? "filter-layer" : group.drawing_sheet ? "drawing-layer" : group.bone ? "bone" : "group", group);
    write_children(group.children);
    stream << "]"; write_dimension(stream, group);
    if (group.particles_3d) stream << ",\"particles3d_role\":\"" << particle_3d_role_info(group.particles_3d->role)->id << '"';
    if (group.particles_3d && !group.layout && !group.layout_fields.empty()) {
      stream << ",\"layout_fields\":";
      write_field_assignments(stream, document, group.id, group.layout_fields);
    }
    if (group.particles_3d && !group.particles_3d->target.empty())
      stream << ",\"particles3d_target\":\"" << group.particles_3d->target.text() << '"';
    if (group.particles_3d && !group.particles_3d->condition.empty())
      stream << ",\"particles3d_condition\":\"" << group.particles_3d->condition.text() << '"';
    if (group.particles_3d && !group.particles_3d->source.empty())
      stream << ",\"particles3d_source\":\"" << group.particles_3d->source.text() << '"';
    if (const auto* list = group.particles_3d ? particle_3d_object_list(group.particles_3d->role) : nullptr) {
      const auto& objects = (*group.particles_3d).*list->member;
      if (!objects.empty()) {
        stream << ",\"" << list->json << "\":[";
        for (std::size_t index = 0; index < objects.size(); ++index)
          stream << (index ? "," : "") << '"' << objects[index].text() << '"';
        stream << "]";
      }
    }
    if (group.particles_3d && (particle_3d_has_appearance(group.particles_3d->role) || group.particles_3d->role == Particle3DRole::trail))
      write_particle_look_life(stream,*group.particles_3d);
    if (group.selection_object) stream << ",\"selection_object\":{\"include\":\"" << escaped(group.selection_object->include)
        << "\",\"exclude\":\"" << escaped(group.selection_object->exclude) << "\"}";
    if (group.editorial) write_editorial(stream, *group.editorial);
#include "serialization_alembic_encode.inc"
    // Component channels (composition, perspective, recording, Filter Layer,
    // Bone and IK settings) are fields of the group record.
    if (group.composition) {
      stream << ",\"composition\":{\"source\":\"" << group.composition->source.text() << '"';
      const auto& shot = *group.composition;
      if (!shot.action.empty()) stream << ",\"action\":\"" << escaped(shot.action) << '"';
      if (!shot.dialogue.empty()) stream << ",\"dialogue\":\"" << escaped(shot.dialogue) << '"';
      if (!shot.voice.empty()) stream << ",\"voice\":\"" << escaped(shot.voice) << '"';
      if (!shot.voice_clip.text().empty()) stream << ",\"voice_clip\":\"" << shot.voice_clip.text() << '"';
      if (!shot.voice_source.empty()) stream << ",\"voice_source\":\"" << escaped(shot.voice_source) << '"';
      // Storyboard shot details: only the set groups, by token.
      if (std::ranges::any_of(shot.details, [](std::uint8_t value) { return value != 0; })) {
        stream << ",\"details\":{";
        bool first = true;
        for (std::size_t index = 0; index < kShotDetailCount; ++index) {
          const auto* choice = shot_choice(shot.details, ShotDetail(index));
          if (!choice) continue;
          stream << (first ? "" : ",") << '"' << kShotDetailGroups[index].token << "\":\"" << choice->token << '"';
          first = false;
        }
        stream << '}';
      }
      stream << '}';
    }
    if (group.layout) {
      write_layout(stream, document, group.id, *group.layout);
      stream << ",\"layout_fields\":"; write_field_assignments(stream, document, group.id, group.layout_fields);
    }
    if (group.recording) {
      const auto& r = *group.recording;
#include "serialization_recording_encode.inc"
    }
    if (group.perspective) {
#include "serialization_perspective_encode.inc"
    }
    if (group.pattern) {
      // Pattern settings are structural, never keyed: written here in full.
      const auto& p = *group.pattern;
      stream << ",\n      \"pattern\":{\"quality\":\"" << pattern_quality_name(p.quality)
             << "\",\"lattice\":\"" << pattern_lattice_name(p.lattice)
             << "\",\"output\":\"" << pattern_output_name(p.output) << '"';
      // Offset is continuous: write round-trip precision so the lattice keeps its shift.
      const auto saved_precision = stream.precision(17);
      for (const auto& spec : kPatternNumbers)
        stream << ",\"" << spec.property.substr(8) << "\":" << p.*spec.member;
      stream.precision(saved_precision);
      stream << '}';
    }
    if (group.live_paint) {
      // Gap and Expand are fields of the group record; each fill's color is a
      // field of its own record next to the face it was made on.
      stream << ",\n      \"live_paint\":{\"fills\":[";
      for (std::size_t i = 0; i < group.live_paint->fills.size(); ++i) {
        const auto& fill = group.live_paint->fills[i];
        stream << (i ? "," : "") << "{\"id\":\"" << fill.id.text() << "\",\"area\":" << decimal(fill.area) << ",\"boundary\":[";
        for (std::size_t k = 0; k < fill.boundary.size(); ++k)
          stream << (k ? "," : "") << "[\"" << fill.boundary[k].source.text() << "\"," << fill.boundary[k].element << ','
                 << (fill.boundary[k].reversed ? 1 : 0) << ']';
        stream << ']';
        bool first = false;
        write_authored_record(stream, document, AuthoredRecord::live_paint_fill, group.id, {fill.id}, ",", first);
        stream << '}';
      }
      stream << "]}";
    }
    if (group.drawing_sheet) {
      const auto write_exposure = [&](const DrawingExposure& e) { write_drawing_exposure(stream, e); };
      stream << ",\n      \"exposures\": [";
      for (std::size_t i = 0; i < group.drawing_sheet->exposures.size(); ++i) {
        stream << (i ? "," : "");
        write_exposure(group.drawing_sheet->exposures[i]);
      }
      stream << "]";
      if (!group.drawing_sheet->roles.empty()) {
        stream << ",\n      \"drawing_roles\": [";
        for (std::size_t i = 0; i < group.drawing_sheet->roles.size(); ++i) {
          const auto& r = group.drawing_sheet->roles[i];
          stream << (i ? "," : "") << "[\"" << r.drawing.text() << "\"," << int(r.role) << "]";
        }
        stream << "]";
      }
      if (!group.drawing_sheet->onion) stream << ",\n      \"onion\": false";
      if (const auto& chart = group.drawing_sheet->mouth_chart) {
        stream << ",\n      \"mouth_chart\": {\"dialogue\":\"" << chart->dialogue.text() << "\",\"phonemes\":[";
        for (std::size_t i = 0; i < chart->phonemes.size(); ++i)
          stream << (i ? "," : "") << "[\"" << escaped(chart->phonemes[i].label) << "\",\"" << chart->phonemes[i].drawing.text() << "\"]";
        stream << "]}";
      }
      if (!group.drawing_sheet->takes.empty()) {
        stream << ",\n      \"takes\": [";
        for (std::size_t t = 0; t < group.drawing_sheet->takes.size(); ++t) {
          const auto& take = group.drawing_sheet->takes[t];
          stream << (t ? "," : "") << "{\"name\":\"" << escaped(take.name) << "\",\"exposures\":[";
          for (std::size_t i = 0; i < take.exposures.size(); ++i) {
            stream << (i ? "," : "");
            write_exposure(take.exposures[i]);
          }
          stream << "]}";
        }
        stream << "],\n      \"active_take\": " << group.drawing_sheet->active_take;
      }
      if (!group.drawing_sheet->library_links.empty()) {
        stream << ",\n      \"library_links\": [";
        for (std::size_t i = 0; i < group.drawing_sheet->library_links.size(); ++i) {
          const auto& link = group.drawing_sheet->library_links[i];
          stream << (i ? "," : "") << "[\"" << escaped(link.asset) << "\",\"" << link.source.text() << "\",\"" << link.drawing.text() << "\"]";
        }
        stream << "]";
      }
      if (const auto& scan = group.drawing_sheet->scan_cleanup)
        stream << ",\n      \"scan_cleanup\": {\"enabled\":" << (scan->enabled ? "true" : "false")
               << ",\"paper\":" << decimal(scan->paper) << ",\"ink\":" << decimal(scan->ink)
               << ",\"remove_paper\":" << (scan->remove_paper ? "true" : "false") << '}';
      if (const auto& marks = group.drawing_sheet->scan_registration)
        stream << ",\n      \"scan_registration\": {\"reference\":\"" << marks->reference.text()
               << "\",\"ax\":" << decimal(marks->a.x) << ",\"ay\":" << decimal(marks->a.y)
               << ",\"bx\":" << decimal(marks->b.x) << ",\"by\":" << decimal(marks->b.y)
               << ",\"radius\":" << decimal(marks->radius) << '}';
    }
    if (group.bone) {
      const auto& b = *group.bone;
      stream << ",\n      \"bone\": {\"length\":" << decimal(b.length)
             << ",\"rest_x\":" << decimal(b.rest.position.x) << ",\"rest_y\":" << decimal(b.rest.position.y)
             << ",\"rest_rotation\":" << decimal(b.rest.rotation);
      // Only a file saved in Setup Mode holds a pose; loading returns it.
      if (b.held_pose != BoneRest{})
        stream << ",\"held_x\":" << decimal(b.held_pose.position.x) << ",\"held_y\":" << decimal(b.held_pose.position.y)
               << ",\"held_rotation\":" << decimal(b.held_pose.rotation);
      stream << '}';
    }
    if (plain_null(group) && group.null_display != NullDisplayIntent{}) {
      stream << ",\n      \"null_display\": {";
      bool first = true;
      write_authored_record(stream, document, AuthoredRecord::null_display, group.id, {}, ",", first);
      stream << '}';
    }
    stream << "\n    }";
    emitted_node = true;
  }
