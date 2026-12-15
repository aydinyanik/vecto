#pragma once
// Settings > Interface "Windows Explorer": lets a zip copy of Vecto open .vecto files
// from Explorer and show their saved thumbnails. The Store package declares the file
// type in its manifest instead, so the setting is offered only to unpackaged copies.
#include <QtCore/QString>

namespace vecto::ui::windows {

// True on Windows when this copy runs outside an MSIX package.
[[nodiscard]] bool file_type_registration_available();

// True when Explorer's .vecto registration for this user points at this executable.
[[nodiscard]] bool file_type_registered_here();

// Writes the per-user (HKEY_CURRENT_USER, no administrator rights) .vecto file type,
// open command and thumbnail handler for this executable. Empty on success, else
// the reason it failed.
[[nodiscard]] QString register_file_type();

}  // namespace vecto::ui::windows
