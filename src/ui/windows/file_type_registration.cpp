#include "file_type_registration.hpp"

#ifdef _WIN32
#include <QtCore/QCoreApplication>
#include <QtCore/QDir>
#include <QtCore/QFileInfo>

#include <windows.h>
#include <appmodel.h>
#include <shlobj.h>

#include <string>
#endif

namespace vecto::ui::windows {

#ifdef _WIN32
namespace {

constexpr wchar_t kProgId[] = L"Vecto.Document";
// IThumbnailProvider handler key and VectoThumbnails.dll's class (vecto_thumbnails_win.cpp).
constexpr wchar_t kThumbnailHandlerKey[] = L"Software\\Classes\\.vecto\\ShellEx\\{e357fccd-a995-4576-b01f-234630154e96}";
constexpr wchar_t kThumbnailClass[] = L"{BD6C0A91-56AA-4DA1-82AC-E42231B8048A}";

std::wstring native(const QString& path) {
  return QDir::toNativeSeparators(path).toStdWString();
}

std::wstring open_command() {
  return L"\"" + native(QCoreApplication::applicationFilePath()) + L"\" \"%1\"";
}

// Sets `name` (empty: the default value) of HKCU\`key` to `value`.
bool set_value(const std::wstring& key, const wchar_t* name, const std::wstring& value) {
  HKEY handle{};
  if (RegCreateKeyExW(HKEY_CURRENT_USER, key.c_str(), 0, nullptr, 0, KEY_SET_VALUE, nullptr, &handle, nullptr) !=
      ERROR_SUCCESS)
    return false;
  const auto bytes = static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t));
  const bool written = RegSetValueExW(handle, name, 0, REG_SZ, reinterpret_cast<const BYTE*>(value.c_str()), bytes) ==
      ERROR_SUCCESS;
  RegCloseKey(handle);
  return written;
}

std::wstring read_value(const std::wstring& key) {
  wchar_t value[2048]{};
  DWORD bytes = sizeof(value) - sizeof(wchar_t);
  if (RegGetValueW(HKEY_CURRENT_USER, key.c_str(), nullptr, RRF_RT_REG_SZ, nullptr, value, &bytes) != ERROR_SUCCESS)
    return {};
  return value;
}

}  // namespace

bool file_type_registration_available() {
  UINT32 length{};
  return GetCurrentPackageFullName(&length, nullptr) == APPMODEL_ERROR_NO_PACKAGE;
}

bool file_type_registered_here() {
  const auto command = read_value(std::wstring(L"Software\\Classes\\") + kProgId + L"\\shell\\open\\command");
  return !command.empty() &&
      CompareStringOrdinal(command.c_str(), -1, open_command().c_str(), -1, TRUE) == CSTR_EQUAL;
}

QString register_file_type() {
  const std::wstring classes = L"Software\\Classes\\";
  const std::wstring program = classes + kProgId;
  const auto executable = native(QCoreApplication::applicationFilePath());
  const auto handler = QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("VectoThumbnails.dll"));
  bool ok = set_value(classes + L".vecto", nullptr, kProgId) &&
      set_value(classes + L".vecto\\OpenWithProgids", kProgId, L"") &&
      set_value(program, nullptr, L"Vecto Document") &&
      set_value(program, L"FriendlyTypeName", L"Vecto Document") &&
      set_value(program + L"\\DefaultIcon", nullptr, L"\"" + executable + L"\",0") &&
      set_value(program + L"\\shell\\open\\command", nullptr, open_command()) &&
      // Several selected files open as tabs of one Vecto instead of one launch each.
      set_value(program + L"\\shell\\open", L"MultiSelectModel", L"Player");
  const bool thumbnails = QFileInfo::exists(handler);
  if (ok && thumbnails) {
    const auto server = classes + L"CLSID\\" + kThumbnailClass;
    ok = set_value(server, nullptr, L"Vecto Thumbnail Provider") &&
        set_value(server + L"\\InprocServer32", nullptr, native(handler)) &&
        set_value(server + L"\\InprocServer32", L"ThreadingModel", L"Apartment") &&
        set_value(kThumbnailHandlerKey, nullptr, kThumbnailClass);
  }
  // Explorer re-reads file types and icons without a sign-out.
  SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
  if (!ok) return QStringLiteral("Windows did not accept the file type registration.");
  if (!thumbnails)
    return QStringLiteral(".vecto files now open with this copy, but VectoThumbnails.dll is missing next to "
                          "Vecto.exe, so Explorer cannot show their thumbnails.");
  return {};
}

#else

bool file_type_registration_available() {
  return false;
}

bool file_type_registered_here() {
  return false;
}

QString register_file_type() {
  return QStringLiteral("File type registration is only available on Windows.");
}

#endif

}  // namespace vecto::ui::windows
