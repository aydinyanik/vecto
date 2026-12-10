#include "font_manager_platform.hpp"
#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QSettings>
#include <QtCore/QStringList>
#include <windows.h>
#include <shellapi.h>
#include <wincrypt.h>
namespace vecto::ui::windows::font_manager_internal {
QString stored_google_key(QString*) {
  QString google_key;
  QSettings settings;
  const QByteArray encrypted = QByteArray::fromBase64(
      settings.value(QStringLiteral("fontManager/googleApiKey")).toByteArray());
  DATA_BLOB input{static_cast<DWORD>(encrypted.size()),
                  reinterpret_cast<BYTE*>(const_cast<char*>(encrypted.constData()))};
  DATA_BLOB plain{};
  if (CryptUnprotectData(&input, nullptr, nullptr, nullptr, nullptr,
                         CRYPTPROTECT_UI_FORBIDDEN, &plain)) {
    google_key = QString::fromUtf8(reinterpret_cast<char*>(plain.pbData),
                                   static_cast<int>(plain.cbData));
    SecureZeroMemory(plain.pbData, plain.cbData); LocalFree(plain.pbData);
  }
  return google_key;
}
QString user_fonts_directory() {
  return QDir::cleanPath(qEnvironmentVariable("LOCALAPPDATA") + QStringLiteral("/Microsoft/Windows/Fonts"));
}
bool register_user_font(const QString& destination, const QString& family,
    const QString& style, const QString& format, QString* registration, QString* error) {
  HKEY key{};
  const wchar_t* registry_path = L"Software\\Microsoft\\Windows NT\\CurrentVersion\\Fonts";
  if (RegCreateKeyExW(HKEY_CURRENT_USER, registry_path, 0, nullptr, 0, KEY_SET_VALUE,
                      nullptr, &key, nullptr) != ERROR_SUCCESS) {
    *error = QStringLiteral("The per-user font registry could not be opened."); return false;
  }
  const QString value_name = family + u' ' + style +
      (format == QStringLiteral("ttf") ? QStringLiteral(" (TrueType)") : QStringLiteral(" (OpenType)"));
  const auto registry_result = RegSetValueExW(key,
      reinterpret_cast<LPCWSTR>(value_name.utf16()), 0, REG_SZ,
      reinterpret_cast<const BYTE*>(destination.utf16()),
      static_cast<DWORD>((destination.size() + 1) * sizeof(wchar_t)));
  RegCloseKey(key);
  if (registry_result != ERROR_SUCCESS || AddFontResourceExW(
      reinterpret_cast<LPCWSTR>(destination.utf16()), 0, nullptr) == 0) {
    RegOpenKeyExW(HKEY_CURRENT_USER, registry_path, 0, KEY_SET_VALUE, &key);
    if (key) { RegDeleteValueW(key, reinterpret_cast<LPCWSTR>(value_name.utf16())); RegCloseKey(key); }
    *error = QStringLiteral("Windows rejected the font registration; the staged file was rolled back."); return false;
  }
  *registration = value_name;
  return true;
}
bool remove_user_font(const QString& path, const QString& registration, QString* error) {
  if (!RemoveFontResourceExW(reinterpret_cast<LPCWSTR>(path.utf16()), 0, nullptr)) {
    *error = QStringLiteral("Windows refused to release the font. Close applications using it and retry."); return false;
  }
  HKEY key{}; const wchar_t* registry_path = L"Software\\Microsoft\\Windows NT\\CurrentVersion\\Fonts";
  if (RegOpenKeyExW(HKEY_CURRENT_USER, registry_path, 0, KEY_SET_VALUE, &key) != ERROR_SUCCESS ||
      RegDeleteValueW(key, reinterpret_cast<LPCWSTR>(registration.utf16())) != ERROR_SUCCESS || !QFile::remove(path)) {
    if (key) RegCloseKey(key);
    AddFontResourceExW(reinterpret_cast<LPCWSTR>(path.utf16()), 0, nullptr);
    *error = QStringLiteral("Uninstall could not be completed; the font resource was restored."); return false;
  }
  RegCloseKey(key);
  return true;
}
bool reveal_font_file(const QString& path, QString* error) {
  const QStringList arguments{QStringLiteral("/select,"), QDir::toNativeSeparators(path)};
  const auto result = reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr, L"open", L"explorer.exe",
      reinterpret_cast<LPCWSTR>(arguments.join(u' ').utf16()), nullptr, SW_SHOWNORMAL));
  if (result <= 32) { *error = QStringLiteral("File Explorer could not show the selected font."); return false; }
  return true;
}
void notify_fonts_changed() {
  SendMessageTimeoutW(HWND_BROADCAST, WM_FONTCHANGE, 0, 0, SMTO_ABORTIFHUNG, 1000, nullptr);
}
}  // namespace vecto::ui::windows::font_manager_internal
