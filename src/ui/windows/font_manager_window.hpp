#pragma once

#include "font_manager_service.hpp"

#include <QtCore/QPointer>
#include <QtWidgets/QWidget>

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <vector>

class QCheckBox;
class QCloseEvent;
class QComboBox;
class QFrame;
class QKeyEvent;
class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;
class QScrollArea;
class QSlider;
class QSplitter;
class QToolButton;
class QVBoxLayout;

namespace vecto::ui::windows {

struct FontManagerEditorBridge {
  std::function<std::optional<QString>()> capture_selected_text;
  std::function<bool(const QString&, const QString&, int, QString*)> preview_selected;
  std::function<void()> stop_preview;
  std::function<bool(const QString&, const QString&, int, QString*)> apply_selected;
  std::function<void()> installed_fonts_changed;
};

class FontManagerWindow final : public QWidget {
 public:
  explicit FontManagerWindow(FontManagerEditorBridge bridge,
                             QWidget* associated_editor = nullptr);
  ~FontManagerWindow() override;

  void retarget(FontManagerEditorBridge bridge, QWidget* associated_editor);

 protected:
  void closeEvent(QCloseEvent* event) override;
  void keyPressEvent(QKeyEvent* event) override;

 private:
  void build_ui();
  void load_catalog(bool force_refresh);
  void publish_catalog(ManagedFontCatalog catalog);
  void apply_filters();
  void select_family_row(int row);
  void load_selected_family();
  void publish_family(ManagedFontFamilyDetail detail);
  void select_asset(int index);
  void prepare_selected_preview();
  void publish_preview(ManagedFontPreview preview, QString asset_id);
  void update_specimen();
  void update_actions();
  void update_selected_editor_preview();
  void begin_install(bool family);
  void publish_install(FontInstallResult result);
  void cancel_transfer();
  void show_local_providers();
  void show_installed_fonts();
  void show_google_settings();
  void reveal_selected_asset();
  void open_provider_website();
  void refresh_installed_editor_fonts();
  [[nodiscard]] const application::FontFamilySummary* selected_family() const;
  [[nodiscard]] const ManagedFontAsset* selected_asset() const;
  [[nodiscard]] QString selected_subset() const;
  [[nodiscard]] application::FontCatalogFilters current_filters() const;
  void cancel_background_tasks();

  FontManagerEditorBridge bridge_;
  QPointer<QWidget> associated_editor_;
  std::shared_ptr<FontManagerService> service_;
  std::vector<std::shared_ptr<std::atomic_bool>> cancellations_;
  std::shared_ptr<std::atomic_bool> transfer_cancel_;
  ManagedFontCatalog catalog_;
  ManagedFontFamilyDetail detail_;
  std::vector<std::size_t> filtered_;
  std::vector<std::size_t> sorted_order_;  // catalog_.families sorted once per catalog
  QString selected_family_id_;
  QString selected_asset_id_;
  int preview_font_id_{-1};
  std::uint64_t preview_text_font_id_{};
  QString preview_family_;
  bool catalog_busy_{};
  bool detail_busy_{};
  bool preview_busy_{};
  bool install_busy_{};
  bool applying_{};
  bool loading_controls_{};
  bool install_family_mode_{};
  bool apply_after_install_{};
  bool selected_asset_installed_{};
  bool preview_font_environment_published_{};

  QFrame *header_{}, *warning_bar_{}, *filters_panel_{}, *library_panel_{},
      *detail_panel_{}, *action_bar_{};
  QLabel *provider_line_{}, *warning_text_{}, *library_count_{}, *detail_state_{},
      *family_provider_{}, *family_name_{}, *status_stamps_{}, *specimen_{},
      *preview_state_{}, *metadata_{}, *action_title_{}, *action_message_{},
      *selected_text_state_{};
  QPushButton *providers_button_{}, *installed_button_{}, *settings_button_{},
      *refresh_button_{}, *clear_filters_button_{}, *capture_button_{},
      *reveal_button_{}, *website_button_{}, *cancel_button_{}, *apply_button_{};
  QToolButton* install_button_{};
  QCheckBox *preview_selected_{}, *use_selected_text_{}, *apply_after_install_box_{};
  QLineEdit *search_{}, *sample_text_{};
  QComboBox *provider_filter_{}, *style_filter_{}, *category_filter_{},
      *subset_filter_{}, *availability_filter_{}, *license_filter_{},
      *face_subset_{}, *face_style_{}, *asset_choice_{};
  QListWidget* family_list_{};
  QSlider* sample_size_{};
  QVBoxLayout* axes_layout_{};
};

}  // namespace vecto::ui::windows
