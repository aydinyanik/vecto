    {
      check(editor_.timeline.add_or_update_keys({std::string(kTransformPositionX), std::string(kTransformPositionY)}).ok &&
            editor_.timeline.set_current_frame(20).ok, "keyframe notice existing-track fixture");
      sync_panels(); canvas_->setFocus(); wait(40);
      const auto move_before = editor_.session.document();
      const QRect selection_box = canvas_->selection_overlay().selection_geometry();
      const QPointF start(selection_box.left() + selection_box.width() * .25, selection_box.center().y());
      mouse(QEvent::MouseButtonPress, start);
      for (int sample = 1; sample <= 10; ++sample) {
        mouse(QEvent::MouseMove, start + QPointF(sample * 3, sample * 2));
        QApplication::processEvents();
      }
      check(!notice->isVisible(), "keyframe notice not shown during native move preview");
      mouse(QEvent::MouseButtonRelease, start + QPointF(30, 20));
      wait(550);
      auto* undo_keys = notice->findChild<QPushButton*>(QStringLiteral("undoAddedKeyframes"));
      check(editor_.timeline.keyframe_commit_feedback() &&
            editor_.timeline.keyframe_commit_feedback()->moved_owners == std::vector<Uuid>{rectangle} &&
            notice->isVisible() && undo_keys && undo_keys->isVisible(),
            "native committed existing-track move shows keyframe toast");
      const QString evidence = QStringLiteral("evidence/ui/CANVAS-keyframe-added-notice/");
      QDir().mkpath(evidence);
      for (const bool narrow : {false, true}) {
        resize(narrow ? 1100 : 1920, narrow ? 760 : 1080); sync_panels(); wait(80);
        settle_compositor_for_capture();
        const auto image = externally_composed_native_widget(*this);
        check(!image.isNull() && image.save(evidence + (narrow ? QStringLiteral("narrow.png") : QStringLiteral("wide.png"))),
              "capture native keyframe notice");
      }
      if (undo_keys) undo_keys->click();
      wait(250);
      check(editor_.session.document() == move_before && !notice->isVisible(),
            "native toast Undo restores the whole move and keys");
      resize(1920, 1080); sync_panels(); wait(40);
    }
