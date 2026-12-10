#include "cli_render.hpp"
#include "cli_options.hpp"
#include "cli_plan.hpp"
#include "cli_json.hpp"
#include "../application/output_capture.hpp"
#include "../renderer/output_runner.hpp"
#include "../renderer/skia_output.hpp"
#include "../ui/desktop/output_resources.hpp"
#include "vecto/application/output_batch.hpp"
#include "vecto/application/output_channels.hpp"
#include "vecto/core/editor.hpp"
#include <algorithm>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <thread>

namespace vecto::cli {
namespace {
application::OutputCollision collision(core::RenderCollision value) {
  switch(value) {
    case core::RenderCollision::stop: return application::OutputCollision::stop;
    case core::RenderCollision::rename: return application::OutputCollision::rename;
    case core::RenderCollision::skip: return application::OutputCollision::skip_existing;
    case core::RenderCollision::overwrite: return application::OutputCollision::overwrite;
  }
  throw std::runtime_error("Invalid collision policy");
}
application::OutputBatch capture_batch(core::EditorServices& editor,const RenderPlan& plan,std::stop_token stop) {
  application::OutputBatch batch;
  batch.tracked=true;
  application::OutputQueueBudget budget;
  for(const auto& target:plan.targets) {
    if(stop.stop_requested()) throw std::runtime_error("Export cancelled");
    // Headless output waits for simulations instead of refusing them.
    auto snapshot=application::capture_replay_output(editor,target.artboard,target.setting,target.values);
    snapshot.frame=target.start;
    if(!target.channel.empty()) application::set_output_channel(snapshot,{target.channel,target.channel_data});
    ui::desktop::complete_output_fonts(snapshot,stop);
    budget.add(snapshot);
    const auto first=batch.files.size();
    if(target.numbered || core::video_output_format(snapshot.preset.format) ||
        (core::sprite_sheet_output(snapshot.preset) && target.request.frames!=core::RenderFrameMode::current)) {
      auto sequence=application::make_output_sequence(std::move(snapshot),
          {target.start,target.end,target.step},target.prefix);
      for(auto& file:sequence.files) {
        file.collision=collision(target.request.collision);
        batch.files.push_back(std::move(file));
      }
      batch.sequence=true;
    } else {
      application::OutputBatchFile file;
      file.snapshot=std::move(snapshot); file.destination=target.destinations.front();
      file.collision=collision(target.request.collision);
      batch.files.push_back(std::move(file));
    }
    if(target.request.otio_sidecar) application::add_output_sidecar(batch,first,target.prefix);
  }
  return batch;
}
void write_report(const std::filesystem::path& path,std::string_view json) {
  application::OutputPublication publication(std::filesystem::absolute(path),json.size()+1);
  {
    std::ofstream stream(publication.file(),std::ios::binary|std::ios::trunc);
    stream.exceptions(std::ios::failbit|std::ios::badbit);
    stream.write(json.data(),static_cast<std::streamsize>(json.size())); stream.put('\n');
    stream.close();
  }
  publication.commit();
}
std::string_view phase_name(renderer::OutputPhase phase) noexcept {
  switch(phase) {
    case renderer::OutputPhase::evaluating: return "evaluating";
    case renderer::OutputPhase::rendering: return "rendering";
    case renderer::OutputPhase::encoding: return "encoding";
    case renderer::OutputPhase::publishing: return "publishing";
    case renderer::OutputPhase::verifying: return "verifying";
    case renderer::OutputPhase::tracing: return "tracing";
  }
  return "working";
}
}
int render_document(core::Document document,const RenderPlan& plan,const Options& options,std::stop_token stop) {
  application::OutputBatch batch;
  application::OutputJobSummary summary;
  int exit_code=3;
  try {
    if(stop.stop_requested()) throw std::runtime_error("Export cancelled");
    if(options.progress_jsonl) std::cout<<progress_json("preparing",0,plan.samples)<<'\n'<<std::flush;
    std::vector<core::Uuid> artboards;
    for(const auto& target:plan.targets)
      if(std::ranges::find(artboards,target.artboard)==artboards.end()) artboards.push_back(target.artboard);
    auto editor=ui::desktop::prepare_output_editor(std::move(document),artboards,stop);
    editor->session.set_default_transparency_background(plan.transparency_background);
    batch=capture_batch(*editor,plan,stop);
    renderer::OutputRunResult result;
    std::exception_ptr worker_error;
    bool progress_failed{};
    renderer::OutputRunCallbacks callbacks;
    if(options.progress_jsonl) callbacks.progress=[&](const renderer::OutputRunProgress& progress) noexcept {
      try {
        std::cout<<progress_json(phase_name(progress.phase),progress.completed,progress.total)<<'\n'<<std::flush;
        if(!std::cout) progress_failed=true;
      } catch(...) { progress_failed=true; }
    };
    std::jthread output_thread([&] {
      try {
        renderer::OutputRenderer output;
        renderer::OutputRunOptions run_options;
        run_options.collect_preview=false;
        result=renderer::run_output_batch(batch,output,stop,run_options,callbacks);
      } catch(...) { worker_error=std::current_exception(); }
    });
    output_thread.join();
    if(worker_error) std::rethrow_exception(worker_error);
    exit_code=result.state==renderer::OutputRunState::completed?0:
        result.state==renderer::OutputRunState::cancelled?130:3;
    summary=result.summary.value_or(batch.summary(exit_code==0?"Completed":exit_code==130?"Cancelled":"Failed",result.diagnostic));
    for(const auto& error:result.report_errors) {
      if(!summary.diagnostic.empty()) summary.diagnostic+="; ";
      summary.diagnostic+=error;
      if(exit_code==0) { exit_code=3; summary.state="Failed"; }
    }
    if(progress_failed) {
      if(!summary.diagnostic.empty()) summary.diagnostic+="; ";
      summary.diagnostic+="Could not write JSON progress to stdout";
      if(exit_code==0) { exit_code=3; summary.state="Failed"; }
    }
  } catch(const std::exception& error) {
    exit_code=stop.stop_requested()?130:3;
    const auto state=exit_code==130?"Cancelled":"Failed";
    std::string diagnostic=error.what();
    if(!batch.files.empty() && batch.last_report.empty()) {
      try { batch.report(state,diagnostic); }
      catch(const std::exception& report_error) { diagnostic+="; report: "; diagnostic+=report_error.what(); }
    }
    summary=batch.summary(state,diagnostic);
  }
  if(options.report) {
    try { write_report(*options.report,summary_json(summary,exit_code)); }
    catch(const std::exception& error) {
      if(!summary.diagnostic.empty()) summary.diagnostic+="; ";
      summary.diagnostic+="Report publication failed: "; summary.diagnostic+=error.what();
      if(exit_code!=130) { exit_code=3; summary.state="Failed"; }
    }
  }
  if(!summary.diagnostic.empty()) std::cerr<<"vecto-cli: "<<summary.diagnostic<<'\n';
  if(options.progress_jsonl) std::cout<<summary_json(summary,exit_code)<<'\n'<<std::flush;
  else {
    std::cout<<summary.state<<'\n';
    for(const auto& file:summary.files) std::cout<<file.state<<": "<<path_utf8(file.destination)<<'\n';
    if(!summary.manifest.empty()) std::cout<<"Report: "<<path_utf8(summary.manifest)<<'\n';
  }
  return exit_code;
}
}
