#include "vecto/application/lottie_preview.hpp"
#include "lottie_internal.hpp"
#include "vecto/image_io/image_io.hpp"
#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <chrono>
#include <deque>
#include <mutex>
#include <stdexcept>
#include <thread>
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace vecto::application {
namespace {
#ifdef _WIN32
using Socket=SOCKET;
constexpr Socket invalid_socket=INVALID_SOCKET;
void close_socket(Socket socket) { closesocket(socket); }
#else
using Socket=int;
constexpr Socket invalid_socket=-1;
void close_socket(Socket socket) { close(socket); }
#endif
struct SocketOwner {
  Socket value{invalid_socket};
  ~SocketOwner() { if(value!=invalid_socket)close_socket(value); }
};
bool nonblocking(Socket socket) {
#ifdef _WIN32
  u_long enabled=1;return ioctlsocket(socket,FIONBIO,&enabled)==0;
#else
  const auto flags=fcntl(socket,F_GETFL,0);return flags>=0 && fcntl(socket,F_SETFL,flags|O_NONBLOCK)==0;
#endif
}
bool ready(Socket socket,bool write,std::chrono::milliseconds wait) {
  fd_set set;FD_ZERO(&set);FD_SET(socket,&set);
  timeval timeout{static_cast<long>(wait.count()/1000),static_cast<long>(wait.count()%1000*1000)};
  return select(static_cast<int>(socket+1),write?nullptr:&set,write?&set:nullptr,nullptr,&timeout)>0;
}
void send_bytes(Socket socket,std::string_view bytes,std::stop_token stop) {
  const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(10);
  while(!bytes.empty() && !stop.stop_requested() && std::chrono::steady_clock::now()<deadline) {
    if(!ready(socket,true,std::chrono::milliseconds(50)))continue;
    const auto count=static_cast<int>(std::min<std::size_t>(bytes.size(),16384));
#ifdef _WIN32
    const auto sent=send(socket,bytes.data(),count,0);
#else
    const auto sent=send(socket,bytes.data(),static_cast<std::size_t>(count),MSG_NOSIGNAL);
#endif
    if(sent<=0)return;bytes.remove_prefix(static_cast<std::size_t>(sent));
  }
}
}
struct LottiePreviewHost::State {
#ifdef _WIN32
  struct Winsock {
    Winsock() { WSADATA data{};if(WSAStartup(MAKEWORD(2,2),&data)!=0)throw std::runtime_error("Preview socket initialization failed"); }
    ~Winsock() { WSACleanup(); }
  } winsock;
#endif
  SocketOwner server;
  std::string address,prefix,html,viewer,player,license;
  std::mutex mutex;
  std::shared_ptr<const LottieCandidate> current,previous;
  std::uint64_t serial{},previous_serial{};
  std::string focus;
  bool is_stale{};
  LottieViewerTheme viewer_theme;
  // Final comparison frames of the current serial (most recent first). Replaced
  // renderers retire to this thread, which owns their GPU resources.
  LottieReferenceRenderer reference;
  std::vector<LottieReferenceRenderer> retired;
  std::deque<std::pair<std::int64_t,std::shared_ptr<const std::vector<std::uint8_t>>>> references;
  static constexpr std::size_t reference_limit=8;
  // Declared last: the thread stops/joins before sockets and response storage die.
  std::jthread worker;
  State(std::string h,std::string v,std::string p,std::string l)
      :html(std::move(h)),viewer(std::move(v)),player(std::move(p)),license(std::move(l)) {
    if(html.empty() || viewer.empty() || player.empty() || license.empty())throw std::runtime_error("Bundled Lottie preview resources are missing");
    prefix="/"+core::make_uuid_v7().text()+"/";
    server.value=socket(AF_INET,SOCK_STREAM,IPPROTO_TCP);
    if(server.value==invalid_socket)throw std::runtime_error("Cannot create Lottie loopback socket");
    sockaddr_in local{};local.sin_family=AF_INET;local.sin_addr.s_addr=htonl(INADDR_LOOPBACK);local.sin_port=0;
    if(bind(server.value,reinterpret_cast<sockaddr*>(&local),sizeof(local))!=0 || listen(server.value,8)!=0)
      throw std::runtime_error("Cannot bind Lottie preview to loopback");
#ifdef _WIN32
    int size=sizeof(local);
#else
    socklen_t size=sizeof(local);
#endif
    if(getsockname(server.value,reinterpret_cast<sockaddr*>(&local),&size)!=0)throw std::runtime_error("Cannot resolve Lottie preview port");
    address="http://127.0.0.1:"+std::to_string(ntohs(local.sin_port))+prefix;
    worker=std::jthread([this](std::stop_token stop){serve(stop);});
  }
  void retire(bool all) {
    std::vector<LottieReferenceRenderer> old;
    {
      std::lock_guard lock(mutex);old=std::move(retired);retired.clear();
      if(all) {old.push_back(std::move(reference));reference={};references.clear();}
    }
  }
  void serve(std::stop_token stop) {
    while(!stop.stop_requested()) {
      retire(false);
      if(!ready(server.value,false,std::chrono::milliseconds(50)))continue;
      SocketOwner client{accept(server.value,nullptr,nullptr)};
       if(client.value==invalid_socket || !nonblocking(client.value))continue;
      try { respond(client.value,stop); } catch(const std::exception&) { /* A failed viewer request cannot terminate the application. */ }
    }
    retire(true);
  }
  // reference/<serial>/<source frame>.png: cached, else rendered here outside the lock.
  std::shared_ptr<const std::vector<std::uint8_t>> reference_frame(std::string_view resource,std::stop_token stop) {
    resource.remove_prefix(std::string_view("reference/").size());
    const auto slash=resource.find('/');
    if(slash==std::string_view::npos || !resource.ends_with(".png"))return nullptr;
    std::uint64_t wanted{};std::int64_t frame{};
    const auto number=resource.substr(slash+1,resource.size()-slash-1-4);
    if(std::from_chars(resource.data(),resource.data()+slash,wanted).ec!=std::errc{} ||
        std::from_chars(number.data(),number.data()+number.size(),frame).ec!=std::errc{})return nullptr;
    LottieReferenceRenderer render;
    {
      std::lock_guard lock(mutex);
      if(wanted!=serial || !reference)return nullptr;
      for(const auto& [key,png]:references)if(key==frame)return png;
      render=reference;
    }
    auto png=std::make_shared<const std::vector<std::uint8_t>>(render(frame,stop));
    std::lock_guard lock(mutex);
    if(wanted==serial) {
      references.emplace_front(frame,png);
      if(references.size()>reference_limit)references.pop_back();
    }
    return png;
  }
  void respond(Socket client,std::stop_token stop) {
    std::string request;std::array<char,2048> buffer;
    const auto deadline=std::chrono::steady_clock::now()+std::chrono::milliseconds(250);
    while(request.find("\r\n\r\n")==std::string::npos) {
      if(stop.stop_requested() || std::chrono::steady_clock::now()>deadline || request.size()>8192)return;
      if(!ready(client,false,std::chrono::milliseconds(25)))continue;
      const auto count=recv(client,buffer.data(),static_cast<int>(buffer.size()),0);
      if(count<=0)return;request.append(buffer.data(),static_cast<std::size_t>(count));
    }
    const auto space=request.find(' ',4);
    if(!request.starts_with("GET ") || space==std::string::npos)return;
    const auto path=request.substr(4,space-4);
    std::string body,type="text/plain; charset=utf-8",status="404 Not Found";
    std::shared_ptr<const LottieCandidate> pinned,image;
    std::shared_ptr<const std::vector<std::uint8_t>> frame_png;
    std::string_view data;
    if(path.starts_with(prefix)) {
      const auto resource=path.substr(prefix.size());
      status="200 OK";
      if(resource.empty()) { data=html;type="text/html; charset=utf-8"; }
      else if(resource=="viewer.js") { data=viewer;type="text/javascript; charset=utf-8"; }
      else if(resource=="player.js") { data=player;type="text/javascript; charset=utf-8"; }
      else if(resource=="license.txt")data=license;
      else if(resource.starts_with("reference/")) {
        try {
          frame_png=reference_frame(resource,stop);
          if(frame_png) {data={reinterpret_cast<const char*>(frame_png->data()),frame_png->size()};type="image/png";}
          else status="404 Not Found";
        } catch(const std::exception& error) {
          status="500 Internal Server Error";body=std::string("Final reference failed: ")+error.what();data=body;
        }
      }
      else {
        std::lock_guard lock(mutex);
        if(resource=="manifest") {
          using lottie_detail::quote;
          body="{\"serial\":"+std::to_string(serial)+",\"stale\":"+(is_stale?"true":"false")+
              ",\"focus\":"+quote(focus)+",\"target\":\"lottie-web SVG 5.13.0\"";
          const auto& t=viewer_theme;
          body+=",\"theme\":{\"name\":"+quote(t.name)+",\"light\":"+(t.light?"true":"false")+",\"colors\":{\"window\":"+quote(t.window)+
              ",\"panel\":"+quote(t.panel)+",\"control\":"+quote(t.control)+",\"border\":"+quote(t.border)+",\"text\":"+quote(t.text)+
              ",\"muted\":"+quote(t.muted)+",\"accent\":"+quote(t.accent)+",\"status\":"+quote(t.status)+"}}";
          if(current)body+=",\"reference\":"+std::string(reference?"true":"false")+",\"source\":{\"start\":"+std::to_string(current->source_start)+
              ",\"end\":"+std::to_string(current->source_end)+",\"fps\":"+lottie_detail::number(current->source_fps)+"}";
          if(current)body+=",\"candidate\":\"candidate/"+std::to_string(serial)+".json\",\"revision\":"+
              std::to_string(current->source_revision)+",\"bytes\":"+std::to_string(current->json.size())+
              ",\"name\":"+quote(current->name)+",\"quality\":"+quote(lottie_quality_name(current->quality))+
              (current->delivery==LottieAssetDelivery::sidecar?",\"assetsPath\":\"candidate/"+std::to_string(serial)+"/images/\"":"");
          body+='}';data=body;type="application/json";
        } else if(resource=="candidate/"+std::to_string(serial)+".json" && current)pinned=current;
        else if(resource=="candidate/"+std::to_string(previous_serial)+".json" && previous)pinned=previous;
        else {
          // Sidecar PNGs of a pinned candidate: candidate/<serial>/<asset path>.
          status="404 Not Found";
          for(const auto& [index,value]:{std::pair{serial,current},std::pair{previous_serial,previous}}) {
            const auto folder="candidate/"+std::to_string(index)+"/";
            if(!value || value->delivery!=LottieAssetDelivery::sidecar || !resource.starts_with(folder))continue;
            const auto asset=std::ranges::find(value->assets,resource.substr(folder.size()),&LottieAsset::path);
            if(asset==value->assets.end())continue;
            image=value;data={reinterpret_cast<const char*>(asset->png.data()),asset->png.size()};type="image/png";status="200 OK";break;
          }
        }
      }
    }
    if(pinned) { data=pinned->json;type="application/json"; }
    if(status.starts_with("404"))data="Preview resource is unavailable or retired. Refresh the Vecto preview.";
    const auto header="HTTP/1.1 "+status+"\r\nContent-Type: "+type+"\r\nContent-Length: "+
        std::to_string(data.size())+"\r\nCache-Control: no-store\r\nConnection: close\r\n"+
        "X-Content-Type-Options: nosniff\r\nContent-Security-Policy: default-src 'self'; script-src 'self'; style-src 'self' 'unsafe-inline'; img-src 'self' data:; connect-src 'self'; frame-ancestors 'none'\r\n\r\n";
    send_bytes(client,header,stop);send_bytes(client,data,stop);
  }
};
LottiePreviewHost::LottiePreviewHost(std::string h,std::string v,std::string p,std::string l)
    :state_(std::make_unique<State>(std::move(h),std::move(v),std::move(p),std::move(l))) {}
LottiePreviewHost::~LottiePreviewHost()=default;
std::string LottiePreviewHost::url() const { return state_->address; }
void LottiePreviewHost::publish(std::shared_ptr<const LottieCandidate> value,std::string focus,LottieReferenceRenderer reference) {
  if(!value || !value->exportable())throw std::runtime_error("Only a complete supported candidate can be previewed");
  std::lock_guard lock(state_->mutex);
  state_->previous=std::move(state_->current);state_->previous_serial=state_->serial;
  state_->current=std::move(value);++state_->serial;state_->focus=std::move(focus);state_->is_stale=false;
  state_->retired.push_back(std::move(state_->reference));state_->reference=std::move(reference);state_->references.clear();
}
LottieReferenceRenderer lottie_reference_renderer(std::shared_ptr<const OutputSnapshot> capture,const LottieCandidate& candidate,
    LottieRasterizer rasterizer,core::AppearanceProbeRenderer probe) {
  if(candidate.root!=candidate.artboard)return {};
  if(!capture || !rasterizer)throw std::invalid_argument("A Final reference needs the analyzed capture and the production renderer");
  struct Session {
    std::shared_ptr<const OutputSnapshot> capture;
    std::optional<OutputSnapshot> snapshot;
    LottieRasterizer rasterizer;
    core::AppearanceProbeRenderer probe;
  };
  auto session=std::make_shared<Session>(Session{std::move(capture),{},std::move(rasterizer),std::move(probe)});
  // Composition pixels = (artboard-local position - origin) * scale, as the candidate.
  const core::Rect region{candidate.origin.x,candidate.origin.y,candidate.width/candidate.scale,candidate.height/candidate.scale};
  // Recipe-excluded rows are left out here too; consumers still read them.
  std::set<std::string> excluded;
  for(const auto& row:candidate.rows)if(row.excluded && row.id==row.source.text())excluded.insert(row.id);
  return [session,region,excluded=std::move(excluded),scale=candidate.scale,start=candidate.source_start,end=candidate.source_end](std::int64_t frame,std::stop_token stop) {
    if(frame<start || frame>end)throw std::out_of_range("the frame is outside the exported range");
    // The private evaluation copy is made once, on the rendering thread.
    if(!session->snapshot)session->snapshot=*session->capture;
    session->snapshot->frame=frame;
    auto scene=evaluate_output(*session->snapshot,stop,session->probe);
    if(!excluded.empty())lottie_detail::keep_lottie_items(scene,[&](const core::DrawItem& item) {
      return !lottie_detail::excluded_by(session->snapshot->document,excluded,item.owner);
    },stop);
    const auto raster=session->rasterizer(scene,region,scale,stop);
    return image_io::encode_png(raster.width,raster.height,std::span<const std::array<float,4>>(raster.rgba),{},{},stop);
  };
}
void LottiePreviewHost::stale(bool value) { std::lock_guard lock(state_->mutex);state_->is_stale=value; }
void LottiePreviewHost::theme(LottieViewerTheme value) {
  const auto color=[](const std::string& text) {
    return text.size()==7 && text[0]=='#' && std::ranges::all_of(text.substr(1),[](char c){return std::isxdigit(static_cast<unsigned char>(c))!=0;});
  };
  for(const auto* text:{&value.window,&value.panel,&value.control,&value.border,&value.text,&value.muted,&value.accent,&value.status})
    if(!color(*text))throw std::invalid_argument("Lottie viewer theme colors must be #RRGGBB");
  std::lock_guard lock(state_->mutex);state_->viewer_theme=std::move(value);
}
} // namespace vecto::application
