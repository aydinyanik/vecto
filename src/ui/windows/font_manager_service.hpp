#pragma once

#include "vecto/application/font_manager.hpp"

#include <QtCore/QByteArray>
#include <QtCore/QString>
#include <QtCore/QStringList>

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <vector>

namespace vecto::ui::windows {

struct ManagedFontAsset {
  QString id;
  QString family_id;
  QString subset;
  int weight{400};
  application::FontStyle style{application::FontStyle::normal};
  QString format;
  std::vector<application::FontAxis> axes;
  bool previewable{};
  bool installable{};
};

struct ManagedFontCatalog {
  QString revision;
  std::vector<application::FontFamilySummary> families;
  QStringList warnings;
  QString error;
  [[nodiscard]] bool ok() const noexcept { return error.isEmpty(); }
};

struct ManagedFontFamilyDetail {
  QString revision;
  application::FontFamilySummary family;
  std::vector<ManagedFontAsset> assets;
  QString error;
  [[nodiscard]] bool ok() const noexcept { return error.isEmpty(); }
};

struct ManagedFontPreview {
  QByteArray bytes;
  QString content_id;
  QString family;
  QString style;
  int weight{400};
  std::vector<application::FontAxis> axes;
  QString error;
  [[nodiscard]] bool ok() const noexcept { return error.isEmpty(); }
};

struct LocalFontProviderInfo {
  QString id;
  QString label;
};

struct InstalledFontInfo {
  QString id;
  QString family;
  QString style;
  QString full_name;
  QString source;
  QString container;
  bool vecto_owned{};
  bool uninstallable{};
  QString blocked_reason;
};

struct FontInstallResult {
  int face_count{};
  int installed_count{};
  int already_installed_count{};
  QString installed_face_id;
  QString error;
  bool partial{};
  [[nodiscard]] bool ok() const noexcept { return error.isEmpty(); }
};

struct GoogleKeyStatus {
  enum class Source { none, environment, encrypted_store, error };
  Source source{Source::none};
  QString message;
};

using FontTransferProgress = std::function<void(QString phase, std::uint64_t completed,
                                                std::optional<std::uint64_t> total)>;

// Synchronous, bounded service. The window executes network and filesystem methods on
// disposable worker threads; results are revision checked before publication.
class FontManagerService final {
 public:
  FontManagerService();
  ~FontManagerService();
  FontManagerService(const FontManagerService&) = delete;
  FontManagerService& operator=(const FontManagerService&) = delete;

  [[nodiscard]] ManagedFontCatalog load_catalog(bool force_refresh,
                                                 const std::atomic_bool& canceled);
  [[nodiscard]] ManagedFontFamilyDetail load_family(
      const QString& revision, const QString& family_id, const QString& subset,
      const std::atomic_bool& canceled);
  [[nodiscard]] ManagedFontPreview prepare_preview(
      const QString& revision, const QString& asset_id, const std::atomic_bool& canceled,
      FontTransferProgress progress = {});
  [[nodiscard]] FontInstallResult install_face(
      const QString& revision, const QString& asset_id, bool local_license_acknowledged,
      const std::atomic_bool& canceled, FontTransferProgress progress = {});
  [[nodiscard]] FontInstallResult install_family(
      const QString& revision, const QString& family_id, const QString& subset,
      bool local_license_acknowledged, const std::atomic_bool& canceled,
      FontTransferProgress progress = {});

  [[nodiscard]] std::vector<LocalFontProviderInfo> local_providers() const;
  [[nodiscard]] bool add_local_provider(const QString& path, const QString& label,
                                        QString* error);
  [[nodiscard]] bool rename_local_provider(const QString& id, const QString& label,
                                           QString* error);
  [[nodiscard]] bool remove_local_provider(const QString& id, QString* error);
  [[nodiscard]] bool reveal_local_asset(const QString& revision, const QString& asset_id,
                                        QString* error) const;

  [[nodiscard]] std::vector<InstalledFontInfo> installed_fonts() const;
  [[nodiscard]] bool uninstall_font(const QString& installed_face_id, QString* error);

  [[nodiscard]] GoogleKeyStatus google_key_status() const;
  [[nodiscard]] bool set_google_key(const QString& key, QString* error);
  [[nodiscard]] bool remove_google_key(QString* error);

 private:
  void invalidate_catalog();
  class Impl;
  std::unique_ptr<Impl> impl_;
};

}  // namespace vecto::ui::windows
