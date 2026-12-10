    if (auto* scrollbar = qobject_cast<QScrollBar*>(watched)) {
      if (event->type() == QEvent::MouseButtonPress)
        scrollbar->setCursor(system_cursor(Qt::ClosedHandCursor));
      else if (event->type() == QEvent::Polish || event->type() == QEvent::Show ||
               event->type() == QEvent::Enter || event->type() == QEvent::MouseButtonRelease)
        scrollbar->setCursor(system_cursor(Qt::OpenHandCursor));
    }
