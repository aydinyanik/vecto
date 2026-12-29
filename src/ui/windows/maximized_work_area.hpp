#pragma once

class QWidget;

namespace vecto::ui::windows {

// Keeps a maximized frameless shell clear of an auto-hide taskbar on Windows.
//
// Qt maximizes frameless windows by moving them onto the monitor work area.
// With an auto-hide taskbar that area is the whole monitor, so the shell would
// cover it exactly: Windows then treats Vecto as a full-screen app and never
// reveals the taskbar, and Qt reads the window back as full screen, which
// confuses the maximize/restore state. Leaving one pixel free on each
// auto-hide taskbar edge avoids both. Does nothing on other platforms.
void keep_maximized_clear_of_auto_hide_taskbar(QWidget& shell);

// Takes a maximized or full-screen shell back to a normal window; use this instead
// of QWidget::showNormal() for frameless shells.
//
// A shell first shown maximized is maximized by Windows itself, not only by Qt.
// Qt restores frameless windows with a plain move, which leaves the native state
// set, and then resizes the window back to the work area after every move: it can
// be neither restored nor dragged. This clears the native state first.
void restore_normal_window(QWidget& shell);

}  // namespace vecto::ui::windows
