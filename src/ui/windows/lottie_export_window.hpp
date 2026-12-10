#pragma once
#include "vecto/core/editor_types.hpp"
#include "../../renderer/skia_scene_draw.hpp"
#include <QtWidgets/QDialog>
#include <functional>
#include <memory>

class QVBoxLayout;
namespace vecto::application { struct LottieRecipe; }

namespace vecto::ui::windows {
class LottieExportWindow final : public QDialog {
 public:
  LottieExportWindow(core::EditorServices&, QWidget* parent, std::function<void(core::Uuid)> locate,
      std::function<renderer::TransparencyBackground()> background = {});
  ~LottieExportWindow() override;
  void analyze();
 protected:
  void reject() override;
  void closeEvent(QCloseEvent*) override;
  void showEvent(QShowEvent*) override;
  void resizeEvent(QResizeEvent*) override;
  void changeEvent(QEvent*) override;
  bool eventFilter(QObject*,QEvent*) override;
 private:
  struct State;
  std::unique_ptr<State> state_;
  bool theme_refresh_pending_{};
  void setup_layout();
  void setup_recipes(QVBoxLayout*);
  void draft_changed();
  void apply_recipe(const application::LottieRecipe&);
  void recipe_history(bool redo);
  void sync_recipes();
  void refresh_budget();
  void adapt_layout();
  void poll();
  void refresh_actions();
  void rebuild_report();
  void filter_report();
  void details();
  void refresh_row_choices();
  void apply_raster_density(int density);
  void apply_output_choice(bool excluded);
  void preview(bool focused);
  void preview_skottie();
  void choose_export(bool report);
  void stage_file(QString path,bool report);
};
} // namespace vecto::ui::windows
