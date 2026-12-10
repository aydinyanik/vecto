#pragma once
// Export Game Character (GAME-004, docs/features/game-character-export.md): a ProductDialog that
// checks a defined character (the dry run of the same native plan the bridge preflight returns), shows
// the report rows with their statuses and reasons, lets rows be left out for this export (not saved
// with the document), and runs the export on a worker thread: <name>.vchar.json and its atlas PNG.
#include "product_dialog.hpp"
#include "vecto/application/game_character_export.hpp"

#include <QtCore/QPointer>

#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <stop_token>
#include <string>
#include <thread>

class QComboBox;
class QLabel;
class QLineEdit;
class QProgressBar;
class QTimer;
class QTreeWidget;
class QTreeWidgetItem;
namespace vecto::core { struct EditorServices; }

namespace vecto::application {
class GameCharacterPreview;            // GAME-041
struct GameCharacterPreviewScenes;     // GAME-041
}  // namespace vecto::application

namespace vecto::ui::windows {

class AttributeTabs;             // GAME-041
class GameCharacterPreviewPage;  // GAME-041

// The report's status names: "Live", "Converted", "Baked", "Refused", "Not in output".
[[nodiscard]] QString game_character_status_label(application::GameCharacterStatus status);

class GameCharacterExportWindow final : public ProductDialog {
 public:
  GameCharacterExportWindow(core::EditorServices& editor, QWidget* parent, std::function<void(core::Uuid)> locate);
  ~GameCharacterExportWindow() override;
  // Lists the document's Game Characters (choosing the selected one) and checks it again.
  void reopen();

 protected:
  void changeEvent(QEvent* event) override;

 private:
  enum class State { checked, running, exported };
  // GAME-040: the export's own plan (drift measured, corrections fitted, rendering rows) stays
  // the report while the document, the character and the excluded rows are those it ran on.
  struct ExportedPlan final {
    std::uint64_t revision{};
    core::Uuid root;
    std::set<std::string> excluded;
    application::GameCharacterPlan plan;
  };
  void fill_characters();
  void check();
  void fill_report();  // game_character_export_report.cpp
  void apply_filter();  // GAME-040: rows of the chosen status, their parents as context lines
  void refresh_status_marks();
  void show_detail();
  void save_report();  // GAME-040: the rows as JSON, in the bridge preflight's form
  void show_fit_progress();  // GAME-013: the fitting stage of a running export
  void update_actions();
  void start_export();
  void finish_export(std::optional<application::GameCharacterExport> result, QString failure,
                     application::GameCharacterDestinations destinations, ExportedPlan key,
                     std::vector<std::filesystem::path> written);  // GAME-044: every written file
  void set_state(State state);
  [[nodiscard]] core::Uuid character() const;
  // GAME-041 (game_character_export_preview.cpp): the Game Preview tab's Fit Corrections runs as this
  // window's export job; an export or a fit is kept for the unchanged document (Export does not fit
  // again) and hands its preview to the tab.
  void start_fit();
  void finish_fit(QString failure);
  [[nodiscard]] std::shared_ptr<const application::GameCharacterExport> kept_export(const ExportedPlan& key) const;
  static void hand_over_export(QPointer<GameCharacterExportWindow> window, const application::GameCharacterExport& result,
                               std::shared_ptr<application::GameCharacterPreviewScenes> scenes, ExportedPlan key,
                               bool kept, std::stop_token stop);
  void keep_export(ExportedPlan key, std::shared_ptr<const application::GameCharacterExport> result,
                   std::shared_ptr<application::GameCharacterPreview> preview);
  struct KeptExport final {
    ExportedPlan key;
    std::shared_ptr<const application::GameCharacterExport> result;
  };
  std::optional<KeptExport> kept_;
  AttributeTabs* tabs_{};
  GameCharacterPreviewPage* preview_{};
  bool fitting_{};  // the running job is the Game Preview's fit

  core::EditorServices& editor_;
  std::function<void(core::Uuid)> locate_;
  application::GameCharacterPlan plan_;
  std::optional<ExportedPlan> exported_;  // GAME-040
  std::set<std::string> excluded_;  // row ids left out of this export; never saved
  std::map<std::string, QTreeWidgetItem*> items_;
  State state_{State::checked};
  QComboBox* character_{};
  QLineEdit* folder_{};
  // The report page: counts, list and detail. A later tab strip (Report, Game Preview) holds it.
  QWidget* report_page_{};
  QWidget* counts_{};
  std::array<QLabel*, 5> count_labels_{};
  QComboBox* filter_{};  // GAME-040: All statuses or one status; window state, never saved
  QTreeWidget* report_{};
  QWidget* detail_row_{};
  QLabel* detail_{};
  QPushButton* locate_button_{};
  QLabel* status_{};
  QProgressBar* progress_{};
  QLabel* result_{};
  QLabel* corrections_{};  // GAME-013: the fitted corrections, above the runtime check line
  QLabel* conformance_{};  // GAME-007: the report's last line, Vecto against the runtime
  QWidget* result_spacer_{};  // keeps the result and progress at the top
  QPushButton* check_{};
  QPushButton* save_report_{};  // GAME-040
  QPushButton* close_action_{};
  QPushButton* export_{};
  bool filling_{};
  // GAME-013/040: where the fit is (steps, part, joint), written by the export worker, read by a timer.
  struct FitState final {
    std::mutex mutex;
    application::GameCharacterFitProgress progress;
  };
  std::shared_ptr<FitState> fit_state_;
  QTimer* fit_timer_{};
  std::jthread worker_;
};

}  // namespace vecto::ui::windows
