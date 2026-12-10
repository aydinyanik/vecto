void DesktopHarnessWindow::run_path_blur_diagnostic(const QString& file) {
  canvas_->enable_diagnostic_capture(true);
  const auto opened = editor_.session.open(file.toStdWString());
  if (!opened.ok) {
    qCritical("Path Blur diagnostic open failed: %s", opened.message.c_str());
    QCoreApplication::exit(2);
    return;
  }
  document_path_ = file;
  canvas_->submit_scene();
  sync_panels();
  raise();
  activateWindow();

  struct State final {
    vecto::core::Uuid definition;
    vecto::core::Uuid effect;
    vecto::core::Uuid owner;
    QString output;
    QString report;
    std::array<quint64, 6> frame_hashes{};
    bool failed{};
  };
  auto state = std::make_shared<State>();
  for (const auto& definition : editor_.session.document().appearance.style_definitions()) {
    const auto effect = std::ranges::find(
        definition.effects, vecto::core::EffectType::path_blur,
        &vecto::core::EffectEntry::type);
    if (effect == definition.effects.end()) continue;
    state->definition = definition.id;
    state->effect = effect->id;
    const auto owners = editor_.session.document().appearance.style_owners(definition.id);
    if (!owners.empty()) state->owner = owners.front();
    break;
  }
  if (state->effect.text().empty() || state->owner.text().empty()) {
    qCritical("Path Blur diagnostic found no attached Path Blur effect");
    QCoreApplication::exit(3);
    return;
  }

  state->output = QDir::current().filePath(QStringLiteral("out/diagnostics/path-blur"));
  QDir().mkpath(state->output);
  state->report += QStringLiteral("source=%1\nowner=%2\ndefinition=%3\neffect=%4\n")
      .arg(file, QString::fromStdString(state->owner.text()),
           QString::fromStdString(state->definition.text()),
           QString::fromStdString(state->effect.text()));

  const auto step = std::make_shared<std::function<void(int)>>();
  *step = [this, state, step](int stage) {
    const auto* effects = editor_.session.document().effects.effect_entries(state->definition);
    const auto authored = effects ? std::ranges::find(
        *effects, state->effect, &vecto::core::EffectEntry::id)
        : std::vector<vecto::core::EffectEntry>::const_iterator{};
    const vecto::core::EvaluatedEffect* evaluated{};
    for (const auto& item : editor_.frame.scene().items) {
      if (item.owner != state->owner) continue;
      for (const auto& style : item.style_program) {
        const auto found = std::ranges::find(
            style.effects, state->effect, &vecto::core::EvaluatedEffect::effect);
        if (found != style.effects.end()) evaluated = &*found;
      }
    }
    quint64 tangent_hash = 1469598103934665603ULL;
    if (evaluated) for (const auto& segment : evaluated->path_blur_segments) {
      const auto append = [&](double value) {
        const QByteArray bytes = QByteArray::number(value, 'g', 17);
        for (const auto byte : bytes) {
          tangent_hash ^= static_cast<unsigned char>(byte);
          tangent_hash *= 1099511628211ULL;
        }
      };
      append(segment.from.x); append(segment.from.y);
      append(segment.to.x); append(segment.to.y);
      append(segment.tangent_from.x); append(segment.tangent_from.y);
      append(segment.tangent_to.x); append(segment.tangent_to.y);
    }

    quint64 frame_hash{};
    if (auto gpu_frame = canvas_->consume_diagnostic_frame()) {
      frame_hash = gpu_frame->hash;
      const QImage view(
          gpu_frame->bgra_pixels.data(), static_cast<int>(gpu_frame->width),
          static_cast<int>(gpu_frame->height), static_cast<int>(gpu_frame->width * 4U),
          QImage::Format_ARGB32_Premultiplied);
      view.copy().save(state->output + QStringLiteral("/frame-%1.png").arg(stage));
    } else {
      state->failed = true;
      state->report += QStringLiteral("stage-%1-gpu-readback-missing\n").arg(stage);
    }
    state->frame_hashes[static_cast<std::size_t>(stage)] = frame_hash;
    const auto presenter = canvas_->metrics();
    if (!evaluated || evaluated->path_blur_segments.empty() ||
        presenter.rendering_stopped) state->failed = true;

    state->report += QStringLiteral(
        "stage=%1 revision=%2 generation=%3 authored=%4 evaluated=%5 "
        "distance=%6 radius=%7 strength=%8 segments=%9 tangents=%10 "
        "gpu_frame=%11 warning=%12 evaluated_type=%13 evaluated_source=%14 "
        "presented=%15 stopped=%16 render_ms=%17 full_redraw=%18 "
        "dirty_items=%19 status=%20\n")
        .arg(stage)
        .arg(editor_.session.document().mutation_revision())
        .arg(editor_.frame.scene().generation)
        .arg(authored != (effects ? effects->end()
                                  : std::vector<vecto::core::EffectEntry>::const_iterator{}))
        .arg(evaluated != nullptr)
        .arg(authored != (effects ? effects->end()
                                  : std::vector<vecto::core::EffectEntry>::const_iterator{})
                 ? authored->path_blur_distance : -1.0)
        .arg(authored != (effects ? effects->end()
                                  : std::vector<vecto::core::EffectEntry>::const_iterator{})
                 ? authored->path_blur_radius : -1.0)
        .arg(authored != (effects ? effects->end()
                                  : std::vector<vecto::core::EffectEntry>::const_iterator{})
                 ? authored->path_blur_strength : -1.0)
        .arg(evaluated ? evaluated->path_blur_segments.size() : 0)
        .arg(tangent_hash)
        .arg(frame_hash)
        .arg(evaluated && evaluated->warning
                 ? QString::fromStdString(*evaluated->warning) : QStringLiteral("none"))
        .arg(evaluated ? QString::fromLatin1(
             vecto::core::effect_type_name(evaluated->type).data())
                       : QStringLiteral("none"))
        .arg(evaluated && evaluated->path_blur_source
                 ? QString::fromStdString(evaluated->path_blur_source->text())
                 : QStringLiteral("none"))
        .arg(presenter.frames_presented)
        .arg(presenter.rendering_stopped)
        .arg(presenter.last_renderer_duration_ms, 0, 'f', 3)
        .arg(editor_.frame.scene().full_redraw)
        .arg(editor_.frame.scene().dirty_item_indices.size())
        .arg(status_bar_->message());

    if (stage == 5) {
      QFile output(state->output + QStringLiteral("/report.txt"));
      if (output.open(QIODevice::WriteOnly | QIODevice::Truncate))
        output.write(state->report.toUtf8());
      const bool distinct = state->frame_hashes[0] != state->frame_hashes[1] &&
          state->frame_hashes[1] != state->frame_hashes[2] &&
          state->frame_hashes[2] != state->frame_hashes[3] &&
          state->frame_hashes[3] != state->frame_hashes[4] &&
          state->frame_hashes[4] != state->frame_hashes[5];
      qInfo("Path Blur diagnostic %s: %s",
            distinct && !state->failed ? "passed" : "failed",
            qPrintable(state->output));
      QCoreApplication::exit(distinct && !state->failed ? 0 : 4);
      return;
    }

    vecto::core::ActionResult changed;
    if (stage == 0) {
      vecto::core::EffectProperties properties;
      properties.path_blur_radius = 80.0;
      changed = editor_.effects.set_effect_properties(
          {{state->definition, state->effect}}, properties,
          "Diagnostic Path Blur Radius");
    } else if (stage == 1) {
      vecto::core::EffectProperties properties;
      properties.path_blur_distance = 10.0;
      changed = editor_.effects.set_effect_properties(
          {{state->definition, state->effect}}, properties,
          "Diagnostic Path Blur Distance");
    } else if (stage == 2) {
      vecto::core::EffectProperties properties;
      properties.path_blur_strength = 0.35;
      changed = editor_.effects.set_effect_properties(
          {{state->definition, state->effect}}, properties,
          "Diagnostic Path Blur Strength");
    } else if (stage == 3) {
      changed = editor_.session.set_selection(state->owner);
      const auto* transform = editor_.session.document().transform_of(state->owner);
      if (changed.ok && transform)
        changed = editor_.properties.set_properties({
            {std::string(vecto::core::kTransformPositionX),
             transform->position.x + 80.0}}, "Diagnostic Move Path Blur Target");
      if (changed.ok) (void)editor_.session.clear_selection();
    } else {
      changed = editor_.creation.create_spiral(vecto::core::CreationMode::normal);
      const auto primitive = editor_.session.selection().primary;
      if (changed.ok && primitive) {
        vecto::core::EffectProperties properties;
        properties.path_blur_source = *primitive;
        changed = editor_.effects.set_effect_properties(
            {{state->definition, state->effect}}, properties,
            "Diagnostic Primitive Path Blur Guide");
      }
      if (changed.ok) (void)editor_.session.clear_selection();
    }
    if (!changed.ok) {
      state->failed = true;
      state->report += QStringLiteral("mutation-%1-failed=%2\n")
          .arg(stage + 1).arg(QString::fromStdString(changed.message));
    }
    canvas_->submit_scene();
    sync_panels();
    QTimer::singleShot(700, this, [step, stage] { (*step)(stage + 1); });
  };
  QTimer::singleShot(1000, this, [step] { (*step)(0); });
}
