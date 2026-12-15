#pragma once
// Vecto documents handed to the application from outside: Explorer double-click,
// "Open with", files dropped on Vecto.exe or on the window.
#include <QtCore/QString>
#include <QtCore/QStringList>

class QWidget;

namespace vecto_desktop {

// The document to open for `path`: a .vecto, .svg or .svgz file, or the Project.vecto
// of a .vectoproject folder. Empty when Vecto does not open it as a document.
[[nodiscard]] QString launch_document(const QString& path);

// Documents named on the command line, in order. Options ("--...") are skipped.
[[nodiscard]] QStringList launch_documents(const QStringList& arguments);

#ifdef _WIN32
// Hands `files` to a running Vecto started from the same executable and lets it
// come to the front. True when that window accepted them; this process then exits.
[[nodiscard]] bool forward_to_running_instance(const QStringList& files);

// Marks `window` as the one forwarded files go to.
void accept_forwarded_documents(QWidget& window);

// The files of a forwarded-documents WM_COPYDATA message (`message` is the MSG
// from QWidget::nativeEvent). False for any other message.
[[nodiscard]] bool forwarded_documents(void* message, QStringList& files);
#endif

}  // namespace vecto_desktop
