#include "font_manager_service.hpp"

#include <QtCore/QSettings>

#include <windows.h>
#include <wincrypt.h>

namespace vecto::ui::windows {

GoogleKeyStatus FontManagerService::google_key_status() const {
  const QString environment = qEnvironmentVariable("VECTO_GOOGLE_FONTS_API_KEY");
  if (!environment.isEmpty()) return {GoogleKeyStatus::Source::environment,
      QStringLiteral("Managed by VECTO_GOOGLE_FONTS_API_KEY.")};
  QSettings settings;
  const QByteArray encrypted = QByteArray::fromBase64(
      settings.value(QStringLiteral("fontManager/googleApiKey")).toByteArray());
  if (encrypted.isEmpty()) return {GoogleKeyStatus::Source::none,
      QStringLiteral("No Google Fonts API key is configured. Fontsource remains available.")};
  DATA_BLOB input{static_cast<DWORD>(encrypted.size()),
                  reinterpret_cast<BYTE*>(const_cast<char*>(encrypted.constData()))};
  DATA_BLOB output{};
  if (!CryptUnprotectData(&input, nullptr, nullptr, nullptr, nullptr,
                          CRYPTPROTECT_UI_FORBIDDEN, &output))
    return {GoogleKeyStatus::Source::error,
            QStringLiteral("The encrypted key could not be opened for this Windows user.")};
  SecureZeroMemory(output.pbData, output.cbData); LocalFree(output.pbData);
  return {GoogleKeyStatus::Source::encrypted_store,
          QStringLiteral("An encrypted key is configured for this Windows user.")};
}

bool FontManagerService::set_google_key(const QString& key, QString* error) {
  if (!qEnvironmentVariable("VECTO_GOOGLE_FONTS_API_KEY").isEmpty()) {
    *error = QStringLiteral("The environment-managed key takes precedence."); return false;
  }
  const QByteArray plain = key.toUtf8();
  if (plain.isEmpty() || plain.size() > 512) {
    *error = QStringLiteral("Enter a valid API key of at most 512 bytes."); return false;
  }
  DATA_BLOB input{static_cast<DWORD>(plain.size()),
                  reinterpret_cast<BYTE*>(const_cast<char*>(plain.constData()))};
  DATA_BLOB encrypted{};
  if (!CryptProtectData(&input, L"Vecto Google Fonts API key", nullptr, nullptr,
                        nullptr, CRYPTPROTECT_UI_FORBIDDEN, &encrypted)) {
    *error = QStringLiteral("Windows could not encrypt the API key."); return false;
  }
  const QByteArray storage(reinterpret_cast<char*>(encrypted.pbData),
                           static_cast<int>(encrypted.cbData));
  SecureZeroMemory(encrypted.pbData, encrypted.cbData); LocalFree(encrypted.pbData);
  QSettings settings;
  settings.setValue(QStringLiteral("fontManager/googleApiKey"), storage.toBase64());
  settings.sync(); invalidate_catalog(); return true;
}

bool FontManagerService::remove_google_key(QString* error) {
  if (!qEnvironmentVariable("VECTO_GOOGLE_FONTS_API_KEY").isEmpty()) {
    *error = QStringLiteral("The environment-managed key cannot be removed here."); return false;
  }
  QSettings settings; settings.remove(QStringLiteral("fontManager/googleApiKey"));
  settings.sync(); invalidate_catalog(); return true;
}

}  // namespace vecto::ui::windows
