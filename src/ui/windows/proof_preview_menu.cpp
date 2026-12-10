#include "proof_preview_menu.hpp"
#include "vecto/core/color_commands.hpp"
#include "vecto/core/session_commands.hpp"
#include "file_browser_dialog.hpp"

#include <QtCore/QCoreApplication>
#include <QtCore/QPointer>
#include <QtCore/QSettings>
#include <QtCore/QThreadPool>
#include <QtGui/QActionGroup>
#include <QtWidgets/QMenu>
#include "product_dialog.hpp"
#include <QtWidgets/QWidget>

#include <array>
#include <exception>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <utility>

namespace vecto::ui::windows {
namespace {
QString text(const std::string& value) { return QString::fromStdString(value); }

constexpr std::array<const char*, 4> kIntentNames{"Perceptual", "Relative Colorimetric", "Saturation",
                                                  "Absolute Colorimetric"};

color::icc::RenderingIntent engine_intent(core::ProofIntent intent) {
  return static_cast<color::icc::RenderingIntent>(static_cast<int>(intent));
}

// The document resource as a validated proof profile, or the unresolved reason.
std::shared_ptr<const color::icc::Profile> resolve(const core::IccProfileRef& ref, QString& reason) {
  if (ref->bytes.empty()) {
    reason = QStringLiteral("The document has no ICC resource for sha256 %1.").arg(text(ref->sha256.substr(0, 12)));
    return nullptr;
  }
  try {
    auto profile = color::icc::load(ref->bytes);
    if (profile->info.sha256 != ref->sha256) reason = QStringLiteral("Content digest mismatch.");
    else if (!profile->info.proof_target) reason = text(profile->info.proof_unsupported_reason);
    else return profile;
  } catch (const std::exception& error) { reason = QString::fromUtf8(error.what()); }
  return nullptr;
}

std::array<float, 3> working_color(const QColor& srgb) {
  const auto linear = core::color_in_space(
      {static_cast<float>(srgb.redF()), static_cast<float>(srgb.greenF()), static_cast<float>(srgb.blueF()), 1,
       core::ColorSpace::srgb}, core::ColorSpace::linear_srgb);
  return {static_cast<float>(linear.red), static_cast<float>(linear.green), static_cast<float>(linear.blue)};
}
}  // namespace

core::IccProfileRef proof_icc_resource(const QString& path) {
  std::ifstream file(std::filesystem::path(path.toStdU16String()), std::ios::binary | std::ios::ate);
  if (!file) throw std::runtime_error("The ICC profile could not be opened.");
  const auto size = static_cast<std::streamoff>(file.tellg());
  if (size <= 0 || size > static_cast<std::streamoff>(color::icc::kMaxProfileBytes))
    throw std::runtime_error("The ICC profile is empty or larger than 4 MiB.");
  std::vector<std::uint8_t> bytes(static_cast<std::size_t>(size));
  file.seekg(0);
  file.read(reinterpret_cast<char*>(bytes.data()), size);
  if (!file) throw std::runtime_error("The ICC profile could not be read.");
  const auto info = color::icc::inspect(bytes);
  if (!info.proof_target) throw std::runtime_error(info.proof_unsupported_reason);
  auto resource = std::make_shared<core::IccProfileResource>();
  resource->sha256 = info.sha256;
  resource->description = info.description;
  resource->bytes = std::move(bytes);
  return {std::move(resource)};
}

ProofPreviewController::ProofPreviewController(core::EditorServices& editor, Apply apply, QObject* parent)
    : QObject(parent), editor_(editor), apply_(std::move(apply)) {
  state_.summary = QStringLiteral("Proof: no printer profile");
  sync();
}

core::ActionResult ProofPreviewController::edit(core::ProofSetup setup) {
  auto result = editor_.colors.set_proof_setup(std::move(setup));
  sync();
  return result;
}

void ProofPreviewController::sync() {
  const auto& setup = editor_.session.document().color.proof_setup();
  if (synced_ && setup == setup_) return;
  synced_ = true;
  setup_ = setup;
  const auto generation = ++generation_;
  if (!setup.profile) {
    publish({{}, nullptr, false, QStringLiteral("Proof: no printer profile"),
             QStringLiteral("Choose a printer/paper ICC profile in Proof Setup.")});
    return;
  }
  const auto name = text(setup.profile->description.empty() ? "sha256 " + setup.profile->sha256.substr(0, 12)
                                                            : setup.profile->description);
  QString reason;
  auto profile = resolve(setup.profile, reason);
  if (!profile) {
    publish({{}, nullptr, false, QStringLiteral("Proof: Unresolved ICC: %1").arg(name),
             QStringLiteral("The proof profile is unresolved: %1 Choose another printer profile.").arg(reason)});
    return;
  }
  State pending{{}, nullptr, false, QStringLiteral("Proof: %1 (preparing)").arg(name), QString()};
  publish(std::move(pending));
  const color::ProofSetupRequest request{std::move(profile), engine_intent(setup.intent), setup.simulate_paper,
                                         setup.simulate_ink};
  const auto intent = QString::fromLatin1(kIntentNames[static_cast<int>(setup.intent)]);
  QPointer<ProofPreviewController> self(this);
  // Compilation, LUT sampling and qualification run on a worker; only the newest
  // request is published.
  QThreadPool::globalInstance()->start([self, generation, request, name, intent] {
    State state;
    const auto result = color::compile_proof_lut(request);
    if (result.lut) {
      const auto simulation = request.simulate_paper ? QStringLiteral("paper white and black ink simulated")
          : request.simulate_ink ? QStringLiteral("black ink simulated")
                                 : QStringLiteral("paper white and ink black mapped to display white and black");
      state = {{}, result.lut, true, QStringLiteral("Proof: %1").arg(name),
               QStringLiteral("Printer profile %1 (sha256 %2), %3, %4. Proof LUT error %5 against the ICC "
                              "reference. Preview exposure other than 0 applies after the proof.")
                   .arg(name, text(result.lut->profile_sha256.substr(0, 12)), intent, simulation)
                   .arg(result.lut->reference_error, 0, 'g', 2)};
    } else {
      state = {{}, nullptr, false, QStringLiteral("Proof: Unresolved ICC: %1").arg(name),
               text(result.unsupported_reason)};
    }
    QMetaObject::invokeMethod(QCoreApplication::instance(), [self, generation, state = std::move(state)]() mutable {
      if (self && self->generation_ == generation) self->publish(std::move(state));
    }, Qt::QueuedConnection);
  });
}

void ProofPreviewController::set_proof_colors(bool enabled) {
  if (proof_colors_ == enabled) return;
  proof_colors_ = enabled;
  present();
}
void ProofPreviewController::set_gamut_warning(bool enabled) {
  if (gamut_warning_ == enabled) return;
  gamut_warning_ = enabled;
  present();
}
void ProofPreviewController::set_warning_color(QColor srgb) {
  if (!srgb.isValid() || warning_color_ == srgb) return;
  warning_color_ = srgb;
  present();
}

void ProofPreviewController::publish(State state) {
  state_ = std::move(state);
  present();
}

void ProofPreviewController::present() {
  color::ProofPresentation presentation;
  if (state_.lut && (proof_colors_ || gamut_warning_))
    presentation = {state_.lut, proof_colors_, gamut_warning_, working_color(warning_color_)};
  if (presentation != state_.presentation || !presentation.lut) {
    if (apply_ && !apply_(presentation) && presentation.lut) {
      state_.detail = QStringLiteral("The canvas presenter could not use the proof. %1").arg(state_.detail);
      presentation = {};
      if (apply_) (void)apply_(presentation);
    }
    state_.presentation = std::move(presentation);
  }
  if (changed) changed();
}

ProofPreviewController* install_proof_preview_menu(QMenu& menu, QWidget& view, core::EditorServices& editor,
                                                   ProofPreviewController::Apply apply,
                                                   std::function<void()> edited) {
  static constexpr auto color_key = "view/proofGamutWarningColor";
  auto* controller = new ProofPreviewController(editor, std::move(apply), &menu);
  controller->set_warning_color(QColor(QSettings().value(QString::fromLatin1(color_key), "#808080").toString()));
  menu.addSeparator();
  auto* proof = menu.addAction(QStringLiteral("Proof Colors"));
  proof->setObjectName(QStringLiteral("ProofColors"));
  proof->setCheckable(true);
  proof->setToolTip(QStringLiteral("Simulate the chosen printer and paper on the canvas. View setting only: "
                                   "artwork colors and exports are unchanged."));
  auto* warning = menu.addAction(QStringLiteral("Gamut Warning"));
  warning->setObjectName(QStringLiteral("ProofGamutWarning"));
  warning->setCheckable(true);
  warning->setToolTip(QStringLiteral("Mark colors the chosen printer profile cannot reproduce."));
  auto* setup_menu = menu.addMenu(QStringLiteral("Proof Setup"));
  setup_menu->setObjectName(QStringLiteral("ProofSetupMenu"));
  setup_menu->setToolTipsVisible(true);
  auto* choose = setup_menu->addAction(QStringLiteral("Choose Printer Profile…"));
  choose->setObjectName(QStringLiteral("ChooseProofProfile"));
  auto* clear = setup_menu->addAction(QStringLiteral("Clear Printer Profile"));
  clear->setObjectName(QStringLiteral("ClearProofProfile"));
  setup_menu->addSeparator();
  auto* intents = new QActionGroup(setup_menu);
  std::array<QAction*, 4> intent_actions{};
  for (std::size_t i = 0; i < intent_actions.size(); ++i) {
    intent_actions[i] = setup_menu->addAction(QString::fromLatin1(kIntentNames[i]));
    intent_actions[i]->setObjectName(QStringLiteral("ProofIntent%1").arg(i));
    intent_actions[i]->setCheckable(true);
    intents->addAction(intent_actions[i]);
  }
  setup_menu->addSeparator();
  auto* paper = setup_menu->addAction(QStringLiteral("Simulate Paper Color"));
  paper->setObjectName(QStringLiteral("ProofSimulatePaper"));
  paper->setCheckable(true);
  auto* ink = setup_menu->addAction(QStringLiteral("Simulate Black Ink"));
  ink->setObjectName(QStringLiteral("ProofSimulateInk"));
  ink->setCheckable(true);
  setup_menu->addSeparator();
  auto* colors = setup_menu->addMenu(QStringLiteral("Gamut Warning Color"));
  colors->setObjectName(QStringLiteral("ProofGamutWarningColor"));
  auto* color_group = new QActionGroup(colors);
  for (const auto& [label, hex] : std::array<std::pair<const char*, const char*>, 4>{
           {{"Gray", "#808080"}, {"Magenta", "#ff00ff"}, {"Green", "#00ff00"}, {"Cyan", "#00ffff"}}}) {
    auto* action = colors->addAction(QString::fromLatin1(label));
    action->setCheckable(true);
    action->setData(QString::fromLatin1(hex));
    color_group->addAction(action);
    QObject::connect(action, &QAction::triggered, controller, [controller, hex] {
      QSettings().setValue(QString::fromLatin1(color_key), QString::fromLatin1(hex));
      controller->set_warning_color(QColor(QString::fromLatin1(hex)));
    });
  }
  auto* active = menu.addAction(QString());
  active->setObjectName(QStringLiteral("ActiveProofProfile"));
  active->setEnabled(false);
  const auto show = [=, &editor] {
    const auto& setup = editor.session.document().color.proof_setup();
    const auto& state = controller->state();
    active->setText(state.summary);
    active->setToolTip(state.detail);
    active->setStatusTip(state.detail);
    proof->setEnabled(state.resolved);
    warning->setEnabled(state.resolved);
    proof->setChecked(controller->proof_colors());
    warning->setChecked(controller->gamut_warning());
    clear->setEnabled(static_cast<bool>(setup.profile));
    intent_actions[static_cast<std::size_t>(setup.intent)]->setChecked(true);
    paper->setChecked(setup.simulate_paper);
    // Paper simulation shows ink black too (absolute colorimetric without BPC).
    ink->setChecked(setup.simulate_ink || setup.simulate_paper);
    ink->setEnabled(!setup.simulate_paper);
    for (auto* action : color_group->actions())
      action->setChecked(QColor(action->data().toString()) == controller->warning_color());
  };
  controller->changed = show;
  show();
  const auto edit = [controller, &editor, &view, edited](auto&& change) {
    auto setup = editor.session.document().color.proof_setup();
    change(setup);
    const auto result = controller->edit(std::move(setup));
    if (!result.ok) show_message(&view, DialogTone::warning, QStringLiteral("Proof Setup"), text(result.message));
    if (edited) edited();
  };
  QObject::connect(proof, &QAction::toggled, controller, [controller](bool on) { controller->set_proof_colors(on); });
  QObject::connect(warning, &QAction::toggled, controller, [controller](bool on) { controller->set_gamut_warning(on); });
  QObject::connect(choose, &QAction::triggered, controller, [edit, &view] {
    FileBrowserRequest request;
    request.title = QStringLiteral("Choose Printer Proof Profile");
    request.filters = QStringLiteral("ICC profiles (*.icc *.icm)");
    const auto path = run_file_browser(&view, request);
    if (path.isEmpty()) return;
    core::IccProfileRef chosen;
    try { chosen = proof_icc_resource(path); }
    catch (const std::exception& error) {
      show_message(&view, DialogTone::warning, QStringLiteral("Unsupported proof profile"), QString::fromUtf8(error.what()));
      return;
    }
    edit([&](core::ProofSetup& setup) { setup.profile = std::move(chosen); });
  });
  QObject::connect(clear, &QAction::triggered, controller, [edit] {
    edit([](core::ProofSetup& setup) { setup.profile = {}; });
  });
  for (std::size_t i = 0; i < intent_actions.size(); ++i)
    QObject::connect(intent_actions[i], &QAction::triggered, controller, [edit, i] {
      edit([i](core::ProofSetup& setup) { setup.intent = static_cast<core::ProofIntent>(i); });
    });
  QObject::connect(paper, &QAction::triggered, controller, [edit](bool on) {
    edit([on](core::ProofSetup& setup) { setup.simulate_paper = on; });
  });
  QObject::connect(ink, &QAction::triggered, controller, [edit](bool on) {
    edit([on](core::ProofSetup& setup) { setup.simulate_ink = on; });
  });
  return controller;
}

}  // namespace vecto::ui::windows
