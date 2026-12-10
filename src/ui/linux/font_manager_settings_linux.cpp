#include "../windows/font_manager_service.hpp"
#include "../windows/font_manager_platform.hpp"

#include <QtCore/QEventLoop>
#include <QtCore/QLibrary>
#include <QtCore/QTimer>
#include <atomic>
#include <thread>

namespace vecto::ui::windows {
namespace {
// Bind the stable libsecret C ABI without requiring its development package.
// Secrets remain in the desktop Secret Service; QSettings never contains key material.
struct SecretSchema;
struct GCancellable;
struct GError;
class SecretApi {
 public:
  QLibrary library{QStringLiteral("libsecret-1.so.0")};
  SecretSchema* (*schema_new)(const char*, int, ...){};
  void (*schema_unref)(SecretSchema*){};
  char* (*lookup)(const SecretSchema*, GCancellable*, GError**, ...){};
  int (*store)(const SecretSchema*, const char*, const char*, const char*, GCancellable*, GError**, ...){};
  int (*clear)(const SecretSchema*, GCancellable*, GError**, ...){};
  void (*password_free)(char*){};
  void (*error_free)(GError*){};
  GCancellable* (*cancel_new)(){};
  void (*cancel)(GCancellable*){};
  void (*object_unref)(void*){};
  bool open() {
    // GLib registers process-wide types and callbacks owned by this library.
    library.setLoadHints(QLibrary::PreventUnloadHint);
    if (!library.load()) return false;
#define VECTO_SECRET_BIND(member, symbol) member = reinterpret_cast<decltype(member)>(library.resolve(symbol)); if (!member) return false
    VECTO_SECRET_BIND(schema_new, "secret_schema_new");
    VECTO_SECRET_BIND(schema_unref, "secret_schema_unref");
    VECTO_SECRET_BIND(lookup, "secret_password_lookup_sync");
    VECTO_SECRET_BIND(store, "secret_password_store_sync");
    VECTO_SECRET_BIND(clear, "secret_password_clear_sync");
    VECTO_SECRET_BIND(password_free, "secret_password_free");
    VECTO_SECRET_BIND(error_free, "g_error_free");
    VECTO_SECRET_BIND(cancel_new, "g_cancellable_new");
    VECTO_SECRET_BIND(cancel, "g_cancellable_cancel");
    VECTO_SECRET_BIND(object_unref, "g_object_unref");
#undef VECTO_SECRET_BIND
    return true;
  }
};
enum class KeyOperation { lookup, store, clear };
struct KeyResult { QString key; QString error; };

KeyResult access_key(KeyOperation operation, const QString& key = {}) {
  SecretApi api;
  if (!api.open()) return {{}, QStringLiteral(
      "Secure key storage requires libsecret-1-0 and a running desktop Secret Service (for example GNOME Keyring).")};
  SecretSchema* schema = api.schema_new("org.vecto.GoogleFonts", 0,
      "application", 0, static_cast<const char*>(nullptr));
  if (!schema) return {{}, QStringLiteral("The secure key schema could not be created.")};
  GCancellable* cancellable = api.cancel_new();
  KeyResult result;
  std::atomic_bool done{false};
  std::thread worker([&] {
    GError* error = nullptr;
    const char* end = nullptr;
    if (operation == KeyOperation::lookup) {
      char* value = api.lookup(schema, cancellable, &error, "application", "Vecto", end);
      if (value) { result.key = QString::fromUtf8(value); api.password_free(value); }
    } else if (operation == KeyOperation::store) {
      QByteArray bytes = key.toUtf8();
      const bool stored = api.store(schema, nullptr, "Vecto Google Fonts API key", bytes.constData(),
          cancellable, &error, "application", "Vecto", end) != 0;
      volatile char* data = bytes.data();
      for (qsizetype i = 0; i < bytes.size(); ++i) data[i] = 0;
      if (!stored) result.error = QStringLiteral("The desktop keyring did not store the API key.");
    } else {
      api.clear(schema, cancellable, &error, "application", "Vecto", end);
    }
    if (error) {
      result.error = QStringLiteral("Secure key storage is unavailable, locked, or was canceled. Unlock the desktop keyring and retry.");
      api.error_free(error);
    }
    done.store(true, std::memory_order_release);
  });
  // Keep painting and the keyring unlock prompt responsive while the existing
  // synchronous service interface waits. Cancellation bounds backend requests.
  QEventLoop loop;
  QTimer poll;
  QTimer timeout;
  timeout.setSingleShot(true);
  QObject::connect(&poll, &QTimer::timeout, &loop, [&] {
    if (done.load(std::memory_order_acquire)) loop.quit();
  });
  QObject::connect(&timeout, &QTimer::timeout, &loop, [&] { api.cancel(cancellable); });
  poll.start(20); timeout.start(30000);
  if (!done.load(std::memory_order_acquire)) loop.exec(QEventLoop::ExcludeUserInputEvents);
  worker.join();
  api.object_unref(cancellable);
  api.schema_unref(schema);
  return result;
}
}

namespace font_manager_internal {
QString stored_google_key(QString* error) {
  auto result = access_key(KeyOperation::lookup);
  if (error) *error = result.error;
  return result.key;
}
}

GoogleKeyStatus FontManagerService::google_key_status() const {
  if (!qEnvironmentVariable("VECTO_GOOGLE_FONTS_API_KEY").isEmpty())
    return {GoogleKeyStatus::Source::environment, QStringLiteral("Managed by VECTO_GOOGLE_FONTS_API_KEY.")};
  const auto result = access_key(KeyOperation::lookup);
  if (!result.error.isEmpty()) return {GoogleKeyStatus::Source::error, result.error};
  if (result.key.isEmpty()) return {GoogleKeyStatus::Source::none,
      QStringLiteral("No Google Fonts API key is configured. Fontsource remains available.")};
  return {GoogleKeyStatus::Source::encrypted_store,
      QStringLiteral("An API key is configured in this user's desktop keyring.")};
}

bool FontManagerService::set_google_key(const QString& key, QString* error) {
  if (!qEnvironmentVariable("VECTO_GOOGLE_FONTS_API_KEY").isEmpty()) {
    *error = QStringLiteral("The environment-managed key takes precedence."); return false;
  }
  if (key.isEmpty() || key.toUtf8().size() > 512 || key.contains(QChar(0))) {
    *error = QStringLiteral("Enter a valid API key of at most 512 bytes."); return false;
  }
  const auto result = access_key(KeyOperation::store, key);
  if (!result.error.isEmpty()) { *error = result.error; return false; }
  invalidate_catalog(); return true;
}

bool FontManagerService::remove_google_key(QString* error) {
  if (!qEnvironmentVariable("VECTO_GOOGLE_FONTS_API_KEY").isEmpty()) {
    *error = QStringLiteral("The environment-managed key cannot be removed here."); return false;
  }
  const auto result = access_key(KeyOperation::clear);
  if (!result.error.isEmpty()) { *error = result.error; return false; }
  invalidate_catalog(); return true;
}
}  // namespace vecto::ui::windows
