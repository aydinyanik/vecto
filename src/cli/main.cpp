#include "cli_options.hpp"
#include "cli_plan.hpp"
#include "cli_json.hpp"
#include "cli_render.hpp"
#include "cli_character.hpp"
#include "vecto/color/cmyk_converter.hpp"
#include "vecto/application/output.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_codec.hpp"
#include "vecto/core/fx_bake.hpp"
#include "vecto/core/depth_ai_analysis.hpp"
#include "application/depth_ai_estimator.hpp"
#include <QtCore/QCoreApplication>
#include <QtCore/QStandardPaths>
#include <QtCore/QString>
#include <QtGui/QGuiApplication>
#include <chrono>
#include <atomic>
#include <csignal>
#include <iostream>
#include <memory>
#include <thread>
#ifdef _WIN32
#include <windows.h>
#include <shellapi.h>
#endif

namespace {
std::atomic_flag interrupted=ATOMIC_FLAG_INIT;
void interrupt(int) { interrupted.test_and_set(std::memory_order_relaxed); }
std::vector<std::string> command_arguments(int argc,char** argv) {
  std::vector<std::string> result;
#ifdef _WIN32
  (void)argc; (void)argv;
  int count{};
  auto** wide=CommandLineToArgvW(GetCommandLineW(),&count);
  if(!wide) throw std::runtime_error("Could not read Unicode command line");
  for(int i=1;i<count;++i) result.push_back(QString::fromWCharArray(wide[i]).toUtf8().toStdString());
  LocalFree(wide);
#else
  for(int i=1;i<argc;++i) result.emplace_back(argv[i]);
#endif
  return result;
}
}
int main(int argc,char** argv) {
  using namespace vecto;
  try {
    const auto strings=command_arguments(argc,argv);
    std::vector<std::string_view> arguments;
    for(const auto& value:strings) arguments.emplace_back(value);
    const auto options=cli::parse_options(arguments);
    if(options.command==cli::Command::help) { std::cout<<cli::help_text(); return 0; }
    std::unique_ptr<QCoreApplication> app;
    const bool renders=options.command==cli::Command::render || options.command==cli::Command::export_character;
    if(renders && !options.dry_run) {
      qputenv("QT_QPA_PLATFORM","offscreen");
      app=std::make_unique<QGuiApplication>(argc,argv);
    } else app=std::make_unique<QCoreApplication>(argc,argv);
    QCoreApplication::setApplicationName(QStringLiteral("Vecto"));
    core::set_cmyk_converter_factory(color::make_cmyk_converter_factory());
    core::Document document;
    core::DocumentViewSettings view_settings;
    const auto loaded=core::DocumentCodec::read(options.document,document,&view_settings);
    if(!loaded.ok) throw std::runtime_error(loaded.message);
    if(options.command==cli::Command::inspect) { cli::print_inspection(document,options.json); return 0; }
    // Derived bakes beside the project (FX Baker frames, 3D particle disk caches) render here too.
    {
      std::error_code error;
      const auto file=std::filesystem::absolute(options.document,error).u8string();
      if(!error)core::FxBakeStore::instance().set_document_path(document.id(),std::string(file.begin(),file.end()));
    }
    // GAME-043: Game Characters; Refused rows that block one exit with cli::kExitRefused.
    std::optional<cli::CharacterPlan> characters;
    cli::RenderPlan plan;
    if(options.command==cli::Command::export_character) {
      characters=cli::plan_characters(document,options);
      if(options.dry_run) {
        const auto results=cli::preflight_characters(*characters);
        return cli::finish_characters(*characters,results,options,cli::character_exit_code(results,false));
      }
    } else {
      plan=cli::plan_render(document,options);
      plan.transparency_background=view_settings.transparency_background.value_or(plan.transparency_background);
      for(const auto& target:plan.targets) {
        const auto background=target.values.transparent_background?core::Color{0,0,0,0}:target.values.background;
        if(const auto warning=application::output_background_warning(target.values.output_preset,background,
            plan.transparency_background);!warning.empty())
          std::cerr<<"vecto-cli: warning: "<<target.artboard_name<<" / "<<target.setting_name<<": "<<warning<<'\n';
      }
      if(options.dry_run) { cli::print_plan(plan,options.json); return 0; }
    }
    // Depth (AI) Fields read the models the desktop installed, under its application folder.
    QCoreApplication::setOrganizationName(QStringLiteral("Vecto"));
    application::configure_depth_ai(application::scan_depth_ai_installation(
        (QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation)+QStringLiteral("/AssetTagging")).toStdU16String()));
    // Analysis workers must end before static destruction, also when the render throws.
    struct StopDepthAi final { ~StopDepthAi() { core::stop_depth_ai_analyses(); } } stop_depth_ai;
    std::signal(SIGINT,interrupt); std::signal(SIGTERM,interrupt);
    std::stop_source cancellation;
    std::jthread signal_monitor([&](std::stop_token stop) {
      while(!stop.stop_requested()) {
        if(interrupted.test(std::memory_order_relaxed)) { cancellation.request_stop(); return; }
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
      }
    });
    if(characters) return cli::export_characters(std::move(document),*characters,options,cancellation.get_token());
    return cli::render_document(std::move(document),plan,options,cancellation.get_token());
  } catch(const std::exception& error) {
    std::cerr<<"vecto-cli: "<<error.what()<<'\n';
    return interrupted.test(std::memory_order_relaxed)?130:2;
  }
}
