#include "ui/overlay.hpp"
#include "ui/preferences.hpp"
#include "ui/judgement_monitor.hpp"
#include "training_version.hpp"
#include <imgui.h>
#include <imgui_internal.h>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <sstream>
#include <algorithm>

namespace {
struct TransportBackend final:training::Backend {
    bool paused{},reversing{},finished{},seek_fails{}; float cursor{};
    bool pause(bool value) override { paused=value; return true; }
    bool seek(float value) override {
        if (seek_fails) return false;
        cursor=value;
        return true;
    }
    bool rate(float) override { return true; }
    bool finish() override { finished=true; return true; }
    bool reverse(bool value) override { reversing=value; return true; }
    training::GaugeConfig gauge_config;
    bool gauge(const training::GaugeConfig& config) override { gauge_config=config; return true; }
    bool fixed_speed{};
    training::LaneSpeedScope speed_scope{training::LaneSpeedScope::ChartOnly};
    bool lane_speed(bool value,training::LaneSpeedScope scope) override { fixed_speed=value; speed_scope=scope; return true; }
    void release_lane_speed() override { fixed_speed=false; }
};
void check(bool ok,const char* message) { if (!ok) throw std::runtime_error(message); }
void only_message(const std::string& text,const char* expected) {
    std::istringstream stream(text); std::string line; unsigned count{};
    while (std::getline(stream,line)) {
        const auto start=line.find_first_not_of(" \t\r");
        if (start==std::string::npos) continue;
        line=line.substr(start,line.find_last_not_of(" \t\r")-start+1);
        auto menu=line; menu.erase(std::remove_if(menu.begin(),menu.end(),[](char c){return c==' ' || c=='[' || c==']';}),menu.end());
        if (line=="Training Master" || menu=="About" || menu=="Preference" || menu=="Shortcut" || menu=="PreferenceShortcutAbout") continue;
        check(line==expected,("idle/error panel unexpected text: "+line).c_str()); ++count;
    }
    check(count==1,"specified message must be rendered exactly once");
}
bool has_color(ImU32 color) {
    const auto* data=ImGui::GetDrawData();
    for (const auto* list:data->CmdLists) for (const auto& vertex:list->VtxBuffer) if (vertex.col==color) return true;
    return false;
}
std::string render(training::Session& session) {
    ImGui::GetCurrentContext()->LogBuffer.clear();
    ImGui::NewFrame();
    ImGui::LogToBuffer();
    training::draw_panel(session);
    const std::string text=ImGui::GetCurrentContext()->LogBuffer.c_str();
    ImGui::LogFinish();
    ImGui::Render();
    return text;
}
std::string render_monitor(training::Session& session) {
    ImGui::GetCurrentContext()->LogBuffer.clear();
    ImGui::NewFrame(); ImGui::LogToBuffer();
    training::draw_judgement_monitor(session.snapshot());
    const std::string text=ImGui::GetCurrentContext()->LogBuffer.c_str();
    ImGui::LogFinish(); ImGui::Render(); return text;
}
bool window_color(const ImGuiWindow* window,ImU32 color,float left,float right) {
    if(!window) return false;
    const float min=window->Pos.x+window->Size.x*left,max=window->Pos.x+window->Size.x*right;
    for(const auto& vertex:window->DrawList->VtxBuffer)
        if(vertex.col==color && vertex.pos.x>=min && vertex.pos.x<=max) return true;
    return false;
}
void activate_transport(training::Session& session,const char* id) {
    ImGuiWindow* controls{};
    const bool finish=std::string_view(id)=="Finish Immediately";
    for (auto* window:ImGui::GetCurrentContext()->Windows) {
        const std::string_view name(window->Name);
        if(finish ? (name.find("training-sidebar")!=name.npos && name.find("training-controls")==name.npos)
                  : name.find("training-controls")!=name.npos) controls=window;
    }
    check(controls!=nullptr,"transport control window must exist");
    const auto item=controls->GetID(training::i18n::label(id));
    ImGui::ActivateItemByID(item); render(session);
}

ImGuiWindow* option_body(ImGuiWindow* options) {
    for(auto* window:ImGui::GetCurrentContext()->Windows)
        if(window->Active && window->ParentWindow==options && (window->Flags&ImGuiWindowFlags_ChildWindow)) return window;
    throw std::runtime_error("selected options page must have a visible body");
}
void click_option_slider(training::Session& session,ImGuiWindow* body,float fraction) {
    const auto thumb=ImGui::GetColorU32(ImGuiCol_SliderGrab);
    for(const auto& vertex:body->DrawList->VtxBuffer) {
        if(vertex.col!=thumb) continue;
        const float x=body->WorkRect.Min.x+fraction*body->WorkRect.GetWidth();
        auto& io=ImGui::GetIO();
        io.AddMousePosEvent(x,vertex.pos.y+2.f); render(session);
        io.AddMouseButtonEvent(0,true); render(session);
        io.AddMouseButtonEvent(0,false); render(session);
        return;
    }
    throw std::runtime_error("options slider thumb missing");
}

}
int main() {
    ImGui::CreateContext();
    const auto config=std::filesystem::temp_directory_path()/(L"training-overlay-"+std::to_wstring(GetCurrentProcessId())+L".ini");
    try {
        std::string config_error;
        std::ofstream(config).close();
        check(training::preferences().load(config,config_error),"overlay preference fixture must initialize");
        auto& io=ImGui::GetIO(); io.IniFilename=nullptr; io.DisplaySize={1360,900}; io.DeltaTime=1.f/60;
        unsigned char* pixels{}; int width{},height{};
        io.Fonts->GetTexDataAsRGBA32(&pixels,&width,&height);
        training::Session session;
        training::show_overlay(true);
        training::set_overlay_failed(false);
        only_message(render(session),"Choose a track to start training.");
        check(has_color(IM_COL32(255,255,0,255)),"waiting message must be yellow");
        training::set_overlay_failed(true);
        const auto failure=render(session);
        only_message(failure,"Training is unavailable. See trainingmaster.log.");
        check(has_color(IM_COL32(255,51,51,255)),"hook failure message must be red");
        training::set_overlay_failed(false);
        const auto ready=render(session);
        only_message(ready,"Choose a track to start training.");
        TransportBackend restricted_backend;
        session.set_access(training::TrainingAccess::UnsupportedMode,restricted_backend);
        only_message(render(session),"Training can only be enabled in Normal or Premium Time.");
        check(has_color(IM_COL32(255,255,0,255)),"unsupported mode warning must be yellow");
        session.set_access(training::TrainingAccess::Demo,restricted_backend);
        only_message(render(session),"Choose a track to start training.");
        session.set_access(training::TrainingAccess::Allowed,restricted_backend);
        training::Track track{"test.vox",12,3,120.f}; track.autoplay_ready=track.camera_ready=true;
        track.lane_speed_ready=true; track.gauge_ready=true;
        auto info=std::make_shared<training::SongInfo>();
        info->title="Test song & title"; info->artist="Test artist"; info->difficulty="GRAVITY  Lv. 18.7";
        track.info=info;
        auto pcm=std::make_shared<training::PcmClip>(); pcm->samples.resize(2,0.f);
        track.reverse_audio=std::make_shared<training::ReverseAsset>(pcm);
        training::Session missing_context;
        missing_context.begin(track,false);
        check(render(missing_context).find("Training could not initialize for this track.")!=std::string::npos,
              "a track with missing context must show its initialization error");
        training::Session transport_failure;
        TransportBackend failing_backend;
        transport_failure.begin(track,true);
        const auto generation=transport_failure.snapshot().generation;
        transport_failure.submit({generation,training::Action::Enable});
        failing_backend.seek_fails=true;
        transport_failure.tick(10,false,failing_backend,.05f);
        check(failing_backend.paused && transport_failure.suppress_result(),
              "failed startup seek must pause gameplay and preserve result protection");
        const auto transport_error=render(transport_failure);
        check(transport_error.find("Transport failed; paused.")!=std::string::npos &&
              transport_error.find("unsupported mode or missing native context")==std::string::npos &&
              transport_error.find("Training could not initialize for this track.")==std::string::npos,
              "failed startup seek must show the transport error without reporting a missing context");
        activate_transport(transport_failure,"Finish Immediately");
        transport_failure.tick(0,true,failing_backend);
        check(failing_backend.finished,"a failed startup seek must keep Finish Immediately available");
        session.begin(track,true);
        const auto playing=render(session);
        check(playing.find("Training is off")==std::string::npos,"training-off explanation must not be displayed");
        training::judgement_monitor::set_available(true);
        training::judgement_monitor::reset();
        training::judgement_monitor::record(2,-.080f,true);
        training::judgement_monitor::record(7,.030f,true);
        auto monitor=render_monitor(session);
        check(monitor.find("S-CRITICAL")!=std::string::npos && monitor.find("Avg.")!=std::string::npos,
              "the average must be visible without hovering");
        const auto* initial_monitor=ImGui::FindWindowByName("##judgement-monitor");
        check(initial_monitor && initial_monitor->Active,
              "the Judgement Monitor window must be active");
        const auto has_marker=[&](float left,float right) {
            // Solid marker cores sample the white atlas pixel. White footer glyphs use their own UVs.
            const auto uv=ImGui::GetFontTexUvWhitePixel();
            for(const auto& v:initial_monitor->DrawList->VtxBuffer) {
                if(v.col!=IM_COL32_WHITE || v.uv.x!=uv.x || v.uv.y!=uv.y) continue;
                const float x=(v.pos.x-initial_monitor->Pos.x)/initial_monitor->Size.x;
                if(x>=left && x<=right) return true;
            }
            return false;
        };
        check(has_marker(.10f,.35f) && has_marker(.55f,.70f),"the monitor must draw both hits in one frame");
        training::judgement_monitor::reset();
        for(int i=0;i<2;++i) training::judgement_monitor::record(3,-.010f,true);
        for(int i=0;i<3;++i) training::judgement_monitor::record(4,0.f,true);
        for(int i=0;i<4;++i) training::judgement_monitor::record(7,.010f,true);
        training::judgement_monitor::set_s_critical_enabled(false);
        monitor=render_monitor(session);
        check(monitor.find("S-CRITICAL")==std::string::npos && monitor.find("CRITICAL")!=std::string::npos,
              "disabled S-CRITICAL must display the five-column layout");
        check(!window_color(initial_monitor,IM_COL32(255,233,42,255),0,1) &&
              window_color(initial_monitor,IM_COL32(255,244,157,255),.45f,.55f),
              "the timing bar must also merge the central grade when S-CRITICAL is disabled");
        check(monitor.find("9")!=std::string::npos && window_color(initial_monitor,IM_COL32(235,242,248,255),.47f,.53f),
              "standard CRITICAL must combine early, central and late counts");
        check(training::judgement_monitor::snapshot().counts[2]==2 && training::judgement_monitor::snapshot().counts[3]==3 &&
              training::judgement_monitor::snapshot().counts[4]==4,"switching layouts must preserve the original counts");
        training::judgement_monitor::set_s_critical_enabled(true);
        monitor=render_monitor(session);
        check(monitor.find("S-CRITICAL")!=std::string::npos,"enabled S-CRITICAL must restore seven columns");
        training::judgement_monitor::reset(); training::judgement_monitor::record(4,-.020f,true);
        const auto red=ImGui::ColorConvertFloat4ToU32({1.f,.42f,.58f,1.f});
        const auto blue=ImGui::ColorConvertFloat4ToU32({.33f,.70f,1.f,1.f});
        render_monitor(session);
        const auto* initial_panel=ImGui::FindWindowByName("###Training Master");
        check(initial_panel && initial_panel->Pos.y==initial_monitor->Pos.y+initial_monitor->Size.y+8.f,
              "the panel must sit directly below the Judgement Monitor");
        check(initial_panel->Pos.y+initial_panel->Size.y<=io.DisplaySize.y,
              "default main window must fit vertically at the normal display size");
        auto directions=[&](ImU32 early,ImU32 late) {
            return window_color(initial_monitor,early,0,.2f) && window_color(initial_monitor,late,.8f,1.f);
        };
        for(const char* label:{"(-) EARLY","LATE (+)"}) {
            const auto first=monitor.find(label);
            check(first!=monitor.npos && monitor.find(label,first+1)==monitor.npos,
                  "each direction should appear only once without hovering");
        }
        check(directions(red,blue),"the shared footer places EARLY on the left and LATE on the right");
        io.AddMousePosEvent(initial_monitor->Pos.x+40,initial_monitor->Pos.y+18);
        for(int i=0;i<20;++i) render_monitor(session);
        for(const auto* window:ImGui::GetCurrentContext()->Windows)
            check(!window->Active || !(window->Flags&ImGuiWindowFlags_Tooltip),"hovering must not duplicate the average");
        auto average_color=[&](ImU32 color) { return window_color(initial_monitor,color,.4f,.6f); };
        check(average_color(red),"the negative average follows the default early color");
        training::judgement_monitor::set_colors_swapped(true); render_monitor(session);
        check(directions(blue,red) && average_color(blue),
              "swapped setting must reverse labels and negative average");
        training::judgement_monitor::reset(); training::judgement_monitor::record(6,.020f,true); render_monitor(session);
        check(average_color(red),"positive average must use swapped late color");
        training::judgement_monitor::set_colors_swapped(false); render_monitor(session);
        check(average_color(blue),"positive average must use default late color");
        const auto full_size=initial_monitor->Size;
        auto rows=training::preferences().snapshot();
        for(unsigned mask=0;mask<16;++mask) {
            rows.show_judgement_counts=(mask&1)!=0;
            rows.show_judgement_band_names=(mask&2)!=0;
            rows.show_early_late=(mask&4)!=0;
            rows.show_average_offset=(mask&8)!=0;
            check(training::preferences().save(rows,config_error),"monitor row selection must save");
            monitor=render_monitor(session);
            check(window_color(initial_monitor,IM_COL32(235,242,248,255),.45f,.55f)==rows.show_judgement_counts,
                  "count visibility must not depend on the other rows");
            check((monitor.find("S-CRITICAL")!=monitor.npos)==rows.show_judgement_band_names &&
                  (monitor.find("NEAR")!=monitor.npos)==rows.show_judgement_band_names,
                  "the band name switch must control all grades");
            check((monitor.find("EARLY")!=monitor.npos)==rows.show_early_late &&
                  (monitor.find("LATE")!=monitor.npos)==rows.show_early_late,
                  "the direction switch must control both labels");
            check((monitor.find("Avg.")!=monitor.npos)==rows.show_average_offset &&
                  average_color(blue)==rows.show_average_offset,"the average must have its own display setting");
            const bool full_height=rows.show_judgement_counts && rows.show_judgement_band_names && rows.show_average_offset;
            check(window_color(initial_monitor,IM_COL32(101,231,247,102),.12f,.32f) &&
                  initial_monitor->Size.x==full_size.x && (full_height?initial_monitor->Size.y==full_size.y:initial_monitor->Size.y<full_size.y),
                  "hiding rows must reclaim height and preserve the timing bar");
            if(mask==0) {
                check(has_marker(.45f,.55f),
                      "the bar alone must retain hit markers");
            }
            render(session);
            check(initial_panel->Pos.y==initial_monitor->Pos.y+initial_monitor->Size.y+8.f,
                  "the default panel must follow the visible monitor rows");
        }
        training::judgement_monitor::reset(); render_monitor(session);
        check(!average_color(red) && !average_color(blue),"zero average must use neutral color");
        check(!has_marker(0,1),"reset removes the active timing marks");
        check(window_color(initial_monitor,IM_COL32(255,73,49,102),0,.12f) &&
              window_color(initial_monitor,IM_COL32(101,231,247,102),.12f,.32f) &&
              window_color(initial_monitor,IM_COL32(255,244,157,102),.31f,.46f) &&
              window_color(initial_monitor,IM_COL32(255,233,42,102),.44f,.56f),
              "the continuous grade bands must remain visible after all marks expire");
        io.AddMousePosEvent(-100.f,-100.f);
        training::judgement_monitor::record(2,-.020f,true);
        training::show_overlay(false); monitor=render_monitor(session);
        check(monitor.find("S-CRITICAL")==std::string::npos && !initial_monitor->Active,
              "Judgement Monitor must default to hidden when the main overlay is closed");
        auto monitor_preferences=training::preferences().snapshot(); monitor_preferences.always_show_judgement_monitor=true;
        check(training::preferences().save(monitor_preferences,config_error),"monitor visibility fixture must save");
        monitor=render_monitor(session);
        check(monitor.find("S-CRITICAL")!=std::string::npos && initial_monitor->Active &&
              (initial_monitor->Flags&ImGuiWindowFlags_NoInputs)==ImGuiWindowFlags_NoInputs,
              "always-show keeps the combined window visible without stealing input");
        monitor_preferences.always_show_judgement_monitor=false;
        check(training::preferences().save(monitor_preferences,config_error),"monitor visibility fixture must restore default");
        training::show_overlay(true);
        render_monitor(session);
        const auto original_monitor_pos=initial_monitor->Pos;
        const auto original_monitor_size=initial_monitor->Size;
        const ImVec2 bar{original_monitor_pos.x+50,original_monitor_pos.y+original_monitor_size.y*.62f};
        io.AddMousePosEvent(bar.x,bar.y); render_monitor(session);
        io.AddMouseButtonEvent(0,true); render_monitor(session);
        io.AddMousePosEvent(bar.x+40,bar.y+30); render_monitor(session);
        io.AddMouseButtonEvent(0,false); render_monitor(session);
        check(initial_monitor->Pos.x==original_monitor_pos.x+40 && initial_monitor->Pos.y==original_monitor_pos.y+30,
              "dragging the timing bar moves the entire monitor");
        ImGui::SetWindowPos("##judgement-monitor",original_monitor_pos);
        const ImVec2 grip{initial_monitor->Pos.x+original_monitor_size.x-4.f,initial_monitor->Pos.y+original_monitor_size.y-4.f};
        io.AddMousePosEvent(grip.x,grip.y); render_monitor(session);
        io.AddMouseButtonEvent(0,true); render_monitor(session);
        io.AddMousePosEvent(grip.x+120.f,grip.y+48.f); render_monitor(session);
        io.AddMouseButtonEvent(0,false); render_monitor(session);
        check(initial_monitor->Size.x==original_monitor_size.x && initial_monitor->Size.y==original_monitor_size.y,
              "dragging a corner must preserve the monitor's preset dimensions");
        ImGui::SetWindowPos("##judgement-monitor",original_monitor_pos);
        io.AddMousePosEvent(-100.f,-100.f);
        const float default_monitor_font=initial_monitor->FontRefSize;
        const float panel_font=initial_panel->FontRefSize;
        monitor_preferences.judgement_monitor_size=training::JudgementMonitorSize::Large;
        check(training::preferences().save(monitor_preferences,config_error),"large monitor preset must save");
        render_monitor(session);
        const auto large_size=initial_monitor->Size;
        const float large_font=initial_monitor->FontRefSize;
        check(large_font>default_monitor_font && large_size.x>original_monitor_size.x && large_size.y>original_monitor_size.y,
              "the large preset must grow the monitor and its text");
        monitor_preferences.judgement_monitor_size=training::JudgementMonitorSize::ExtraLarge;
        check(training::preferences().save(monitor_preferences,config_error),"extra large monitor preset must save");
        render_monitor(session); render(session);
        check(initial_monitor->FontRefSize>large_font && initial_monitor->Size.x>large_size.x && initial_monitor->Size.y>large_size.y &&
              initial_panel->FontRefSize==panel_font,"the extra large preset must keep the main font unchanged");
        check(initial_panel->Pos.y>=initial_monitor->Pos.y+initial_monitor->Size.y && initial_panel->Pos.y+initial_panel->Size.y<=io.DisplaySize.y,
              "increasing the preset must keep the default main panel clear of the monitor");
        using Size=training::JudgementMonitorSize;
        const float previous_font=ImGui::GetStyle().FontSizeBase;
        ImGui::GetStyle().FontSizeBase=15.f;
        for(float canvas_width:{1360.f,1080.f,800.f}) {
            io.DisplaySize.x=canvas_width;
            const auto measure=[&](Size size) {
                monitor_preferences.judgement_monitor_size=size;
                check(training::preferences().save(monitor_preferences,config_error),"monitor preset must save");
                render_monitor(session);
                check(initial_monitor->Pos.x>=0 && initial_monitor->Pos.x+initial_monitor->Size.x<=canvas_width,
                      "every monitor preset must fit the canvas");
                render(session);
                check(initial_panel->Pos.y==initial_monitor->Pos.y+initial_monitor->Size.y+8.f,
                      "the main panel must follow the scaled monitor height");
                return initial_monitor->Size;
            };
            const auto normal=measure(Size::Default);
            const auto large=measure(Size::Large);
            const auto extra=measure(Size::ExtraLarge);
            check(std::abs(large.x-1.5f*normal.x)<=1 && std::abs(extra.x-2.f*normal.x)<=1 &&
                  std::abs(large.y-1.5f*normal.y)<=2 && std::abs(extra.y-2.f*normal.y)<=2,
                  "the 150% and 200% presets must scale both dimensions from the same baseline");
        }
        ImGui::GetStyle().FontSizeBase=previous_font;
        io.DisplaySize.x=1360;
        monitor_preferences.judgement_monitor_size=training::JudgementMonitorSize::Default;
        check(training::preferences().save(monitor_preferences,config_error),"monitor preset must restore default");
        render_monitor(session);
        check(initial_monitor->Size.x==original_monitor_size.x && initial_monitor->Size.y==original_monitor_size.y,
              "selecting the default preset must restore the original monitor size");
        check(playing.find("Setting")!=std::string::npos && playing.find("AutoPlay")!=std::string::npos &&
              playing.find("AutoPlay diagnostics")==std::string::npos && playing.find("Block camera movement")!=std::string::npos,
              "Setting must expose AutoPlay and camera controls by default");
        for (const char* expected:{"Music ID","Title","Artist","Difficulty","Test song & title","Test artist","GRAVITY  Lv. 18.7","test.vox"})
            check(playing.find(expected)!=std::string::npos,"playing panel must display song metadata and chart path");
        check(playing.find("button objects")==std::string::npos && playing.find("laser objects")==std::string::npos,
              "chart object counts must be removed");
        check(playing.find("0:00 / 2:00")!=std::string::npos,"transport must show minutes:seconds instead of total seconds");
        check(playing.find("Follow playback")==std::string::npos && playing.find("Loop")==std::string::npos &&
              playing.find("Repeat")==std::string::npos,"Transport must use one loop icon instead of Loop/Repeat checkboxes");
        check(!session.snapshot().autoplay && !session.snapshot().enabled && !session.suppress_result(),
              "displaying AutoPlay controls must not enable training, AutoPlay or taint the track");
        check(playing.find("All")!=std::string::npos,"AutoPlay dropdown shows the default All mode");
        check(playing.find("Hide song visuals")!=std::string::npos && !session.snapshot().hide_song_visuals,
              "song presentation switch is visible and defaults off");
        TransportBackend backend;
        activate_transport(session,"##transport-loop"); session.tick(0,false,backend);
        check(!session.snapshot().loop && !session.snapshot().repeat && !session.snapshot().enabled,
              "loop icon must be disabled before training starts");
        check(playing.find("Fix Lane Speed")!=std::string::npos && !session.snapshot().lane_speed_locked,
              "Setting must expose the speed lock, default off");
        check(playing.find("Chart changes only")!=std::string::npos,
              "Lane Speed dropdown must show the chart-only default");
        for(const char* id:{"AutoPlay","Fix Lane Speed","Block camera movement","Gauge###gauge-enabled"}) {
            activate_transport(session,id); session.tick(0,false,backend);
        }
        check(!session.snapshot().enabled && !session.snapshot().autoplay && !session.snapshot().lane_speed_locked &&
              !session.snapshot().camera_locked && !session.snapshot().gauge.enabled && !session.suppress_result(),
              "settings must not activate training while it is disabled");
        activate_transport(session,"Enable training for this track"); session.tick(0,false,backend);
        check(session.snapshot().enabled && session.suppress_result(),"training must be enabled before settings can be used");
        check(render(session).find("RESULTS / UPLOAD BLOCKED FOR THIS TRACK")==std::string::npos,
              "result blocking remains active without a separate explanation in the panel");
        activate_transport(session,"Fix Lane Speed"); session.tick(1,false,backend);
        check(session.snapshot().lane_speed_locked && backend.fixed_speed && session.suppress_result(),"speed checkbox enables speed lock during training");
        activate_transport(session,"##lane-speed-scope");
        const auto& popups=ImGui::GetCurrentContext()->OpenPopupStack;
        check(popups.Size && popups.back().Window,"Lane Speed scope dropdown must open");
        const auto option_scope=popups.back().Window->GetID(1); // ImGui::Combo scopes each item by its index.
        ImGui::ActivateItemByID(ImHashStr("All",0,option_scope)); render(session);
        session.tick(1,false,backend);
        check(session.snapshot().lane_speed_scope==training::LaneSpeedScope::All && backend.speed_scope==training::LaneSpeedScope::All,
              "choosing All in the Lane Speed dropdown must reach the active lock");
        activate_transport(session,"Fix Lane Speed"); session.tick(1,true,backend);
        check(!session.snapshot().lane_speed_locked && !backend.fixed_speed,"speed checkbox restores native display");
        const auto gauge_label=playing.find("Gauge",playing.find("Fix Lane Speed"));
        const auto gauge_type=playing.find("EFFECTIVE");
        check(gauge_label!=std::string::npos && gauge_type!=std::string::npos && gauge_label<gauge_type,
              "gauge switch label must precede the gauge type dropdown");
        activate_transport(session,"Gauge###gauge-enabled"); session.tick(1,false,backend);
        check(session.snapshot().gauge.enabled && backend.gauge_config.enabled && session.suppress_result(),"gauge checkbox enables protected native control");
        check(render(session).find("Initial Gauge:")!=std::string::npos,"initial blood slider appears below gauge type");
        activate_transport(session,"Gauge###gauge-enabled"); session.tick(1,false,backend);
        check(!session.snapshot().gauge.enabled && !backend.gauge_config.enabled,"gauge checkbox restores native gauge");
        activate_transport(session,"Block camera movement"); session.tick(1,false,backend);
        check(session.snapshot().camera_locked && session.snapshot().enabled && session.suppress_result(),
              "camera checkbox must enable protected training");
        for(unsigned i=0;i<30 && session.snapshot().rewinding;++i) session.tick(session.snapshot().position,true,backend,.05f);
        session.submit({session.snapshot().generation,training::Action::Resume}); session.tick(0,true,backend);
        const auto rate_controls=render(session);
        for(const char* rate:{"0.50x","0.75x","1.00x","1.50x"})
            check(rate_controls.find(rate)!=std::string::npos,"requested rate shortcut must be visible");
        check(rate_controls.find("0.25x")==std::string::npos,"0.25x shortcut must be removed");
        activate_transport(session,"1.50x"); session.tick(1,false,backend);
        check(session.snapshot().rate==1.5f,"1.5x shortcut must set the playback rate");
        check(rate_controls.find("Pitch")!=std::string::npos && rate_controls.find("Pitch (")==std::string::npos &&
              rate_controls.find("Semitone")==std::string::npos && rate_controls.find("Octave")==std::string::npos &&
              rate_controls.find("Original")==std::string::npos,
              "the Pitch section must have no unit or reset button");
        activate_transport(session,"##pitch");
        auto* controls=ImGui::GetCurrentContext()->NavWindow;
        check(controls && ImGui::GetCurrentContext()->NavId==controls->GetID("##pitch"),"pitch slider must take focus");
        auto pitch_rect=controls->NavRectRel[ImGuiNavLayer_Main];
        pitch_rect.Translate(controls->Pos);
        io.AddMousePosEvent(pitch_rect.Min.x+1,pitch_rect.GetCenter().y); render(session);
        io.AddMouseButtonEvent(0,true); render(session); session.tick(1,false,backend);
        check(session.snapshot().pitch_semitones==-12,"left edge must lower the song by an octave");
        io.AddMousePosEvent(pitch_rect.Max.x-1,pitch_rect.GetCenter().y); render(session); session.tick(1,false,backend);
        io.AddMouseButtonEvent(0,false); render(session);
        check(session.snapshot().pitch_semitones==12 && render(session).find("+12")!=std::string::npos,
              "dragging right must raise the song by an octave and show a plus sign");
        // Double-click away from the center so normal slider handling cannot pass as a reset.
        io.AddMousePosEvent(pitch_rect.Min.x+pitch_rect.GetWidth()*.75f,pitch_rect.GetCenter().y); render(session);
        io.AddMouseButtonEvent(0,true); render(session); session.tick(1,false,backend);
        io.AddMouseButtonEvent(0,false); render(session);
        check(session.snapshot().pitch_semitones==6,"a single click must select an intermediate semitone");
        io.AddMouseButtonEvent(0,true); render(session); session.tick(1,false,backend);
        check(session.snapshot().pitch_semitones==0,"double-click must immediately reset pitch");
        io.AddMousePosEvent(pitch_rect.Min.x+1,pitch_rect.GetCenter().y); render(session); session.tick(1,false,backend);
        io.AddMouseButtonEvent(0,false); render(session); session.tick(1,false,backend);
        check(session.snapshot().pitch_semitones==0 && session.snapshot().rate==1.5f,
              "holding and releasing the second click must preserve original pitch and playback speed");
        activate_transport(session,"Block camera movement"); session.tick(1,false,backend);
        check(!session.snapshot().camera_locked && session.suppress_result(),"camera checkbox must release view without restoring eligibility");
        activate_transport(session,"Enable training for this track"); session.tick(1,false,backend);
        check(session.snapshot().enabled && session.native_exit_locked(),"training checkbox must be locked until Finish Immediately");
        session.submit({session.snapshot().generation,training::Action::Enable}); session.tick(32,false,backend);
        render(session);
        activate_transport(session,"##transport-loop"); session.tick(32,false,backend);
        check(session.snapshot().loop && session.snapshot().repeat,"first loop click must enable continuous repeat");
        activate_transport(session,"##transport-loop"); session.tick(32,false,backend);
        check(session.snapshot().loop && !session.snapshot().repeat,"second loop click must return once and pause");
        activate_transport(session,"##transport-loop"); session.tick(32,false,backend);
        check(!session.snapshot().loop && !session.snapshot().repeat,"third loop click must disable both loop flags");
        activate_transport(session,"##transport-rewind"); session.tick(32,false,backend);
        check(session.snapshot().reversing && backend.reversing,"left icon must start continuous reverse playback");
        activate_transport(session,"##transport-pause"); session.tick(31,true,backend);
        check(session.snapshot().paused && backend.paused,"middle icon must pause reverse playback");
        activate_transport(session,"##transport-play"); session.tick(31,true,backend);
        check(!session.snapshot().reversing && !session.snapshot().paused && !backend.reversing && !backend.paused,
              "right icon must restore forward playback");
        session.tick(75,false,backend);
        check(render(session).find("1:15 / 2:00")!=std::string::npos,"minutes display must advance correctly beyond one minute");
        session.begin(track,true);
        check(render(session).find("AutoPlay")!=std::string::npos && !session.snapshot().autoplay,
              "AutoPlay controls must remain visible across tracks while AutoPlay resets off");
        auto premium=track; premium.native_quick_finish=true;
        session.begin(premium,true); backend.finished=false;
        const auto premium_panel=render(session);
        check(premium_panel.find("Finish Immediately")!=std::string::npos && premium_panel.find("Use the game's quick finish")==std::string::npos,
              "Premium Time must expose the same Finish Immediately button as Normal");
        activate_transport(session,"Finish Immediately"); session.tick(0,false,backend);
        check(!backend.finished && !session.suppress_result(),"Finish remains disabled before training has protected the track");
        session.submit({session.snapshot().generation,training::Action::Enable}); session.tick(0,false,backend);
        // The only exit must remain visible even when a long title overflows the smallest panel.
        info->title=std::string(300,'W');
        ImGui::SetWindowSize("###Training Master",{780,400}); render(session); render(session);
        ImGuiWindow *sidebar{},*content{};
        for(auto* window:ImGui::GetCurrentContext()->Windows) {
            const std::string_view name(window->Name);
            if(name.find("training-controls")!=name.npos) content=window;
            else if(name.find("training-sidebar")!=name.npos) sidebar=window;
        }
        check(sidebar && content && content->ScrollMax.y>0 && sidebar->ScrollMax.y<1,
              "long metadata must scroll independently without pushing the finish footer offscreen");
        check(sidebar->DC.CursorMaxPos.y<=sidebar->InnerRect.Max.y+1,
              "finish footer must fit inside the minimum-height panel");
        activate_transport(session,"Finish Immediately"); session.tick(0,true,backend);
        ImGui::SetWindowSize("###Training Master",{1180,680});
        check(backend.finished && !session.snapshot().enabled && session.suppress_result(),
              "Premium Time Finish must stop training through the backend while retaining no-result protection");
        const auto* panel=ImGui::FindWindowByName("###Training Master");
        check(panel!=nullptr,"main overlay window must exist");
        const auto menu=ImHashStr("##MenuBar",0,panel->ID);
        info->title="Test song & title";
        const auto open_options=[&](training::Session& current) {
            ImGui::ActivateItemByID(ImHashStr(training::i18n::label("Preference"),0,menu));
            render(current);
            return render(current);
        };
        const auto general=open_options(session);
        auto* options=ImGui::FindWindowByName(training::i18n::label("Preference"));
        check(options && options->Size.x==520 && options->Size.y==300,"Preference must open at its default size");
        check(general.find("Language")!=std::string::npos && general.find("English")!=std::string::npos &&
              general.find("Background opacity")!=std::string::npos && general.find("90%")!=std::string::npos &&
              general.find("Buffer before IN")==std::string::npos,"General must open first with the current preferences");
        const auto tabs=options->GetID("option-tabs");
        const auto select_tab=[&](const char* tab) {
            ImGui::ActivateItemByID(ImHashStr(training::i18n::label(tab),0,tabs));
            render(session);
            return render(session);
        };
        const auto activate_option=[&](const char* label) {
            ImGui::ActivateItemByID(option_body(options)->GetID(training::i18n::label(label)));
            return render(session);
        };
        const auto close_options=[&] {
            ImGui::ActivateItemByID(options->GetID(training::i18n::label("Close")));
            render(session); render(session);
            check(!options->Active,"Close must dismiss the options window");
        };
        const auto persisted=[&] {
            training::PreferencesStore restarted;
            check(restarted.load(config,config_error),"saved preferences must reload");
            check(restarted.snapshot()==training::preferences().snapshot(),"active values must match the INI");
            return restarted.snapshot();
        };

        click_option_slider(session,option_body(options),.55f);
        check(persisted().background_opacity>.50f && persisted().background_opacity<.60f,"opacity slider must save the percentage");
        const auto record_key=[&](WPARAM key) {
            bool consumed=false;
            training::input_imgui(nullptr,WM_KEYDOWN,key,0,consumed);
            check(consumed,"recording must consume the key");
        };
        activate_option("###overlay-hotkey"); record_key(VK_ESCAPE); render(session);
        check(persisted().hotkey.key==VK_INSERT,"Escape must cancel recording");
        activate_option("###overlay-hotkey"); record_key(VK_F9); render(session);
        check(persisted().hotkey.key==VK_F9,"the recorded hotkey must persist");
        activate_option("###overlay-hotkey");
        select_tab("Chart");
        check(select_tab("General").find("Esc cancels")==std::string::npos && persisted().hotkey.key==VK_F9,"changing tabs must cancel recording");
        activate_option("###overlay-hotkey");
        ImGui::FocusWindow(ImGui::FindWindowByName("###Training Master")); render(session);
        check(render(session).find("Esc cancels")==std::string::npos && persisted().hotkey.key==VK_F9,"loss of focus must cancel recording");
        open_options(session); activate_option("###overlay-hotkey");
        close_options(); open_options(session);
        check(render(session).find("Esc cancels")==std::string::npos,"closing must cancel recording");
        const auto chart=select_tab("Chart");
        check(chart.find("4 measures / column")!=std::string::npos && chart.find("Follow playback")!=std::string::npos,
              "Chart must expose both chart defaults");
        click_option_slider(session,option_body(options),.75f);
        check(persisted().chart_column_measures>4,"the chart slider must save the selected measures");
        const auto file_lock=CreateFileW(config.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
        check(file_lock!=INVALID_HANDLE_VALUE,"fixture must lock the preference file");
        activate_option("Follow playback"); CloseHandle(file_lock);
        check(render(session).find("Cannot save trainingmaster.ini (Windows error")!=std::string::npos && persisted().follow_playback,
              "failed writes must show a footer error and preserve the preference");
        activate_option("Follow playback");
        check(!persisted().follow_playback && render(session).find("Cannot save")==std::string::npos,"a successful edit must clear the error");
        activate_option("Follow playback");
        check(persisted().follow_playback,"chart following must be reversible");

        const auto monitor_page=select_tab("Judgement Monitor");
        for(const char* label:{"Show when the overlay is hidden","Counts","Judge names","EARLY / LATE","Average offset","Default 100%","Large 150%","Extra large 200%"})
            check(monitor_page.find(label)!=std::string::npos,"monitor labels must explain visibility and scaling");
        activate_option("Judge names");
        auto visible_rows=persisted();
        check(visible_rows.show_judgement_counts && !visible_rows.show_judgement_band_names && visible_rows.show_early_late,
              "disabling judge names must leave the other two rows enabled");
        activate_option("Counts"); activate_option("EARLY / LATE"); activate_option("Average offset");
        visible_rows=persisted();
        check(!visible_rows.show_judgement_counts && !visible_rows.show_judgement_band_names && !visible_rows.show_early_late && !visible_rows.show_average_offset,
              "all monitor rows can be disabled from preferences");
        activate_option("Counts"); activate_option("Judge names"); activate_option("EARLY / LATE"); activate_option("Average offset");
        activate_option("Extra large 200%");
        check(persisted().judgement_monitor_size==training::JudgementMonitorSize::ExtraLarge,"monitor size must persist");
        activate_option("Default 100%"); activate_option("Show when the overlay is hidden");
        check(persisted().always_show_judgement_monitor && persisted().judgement_monitor_size==training::JudgementMonitorSize::Default,
              "the visibility switch and default monitor size must persist");
        activate_option("Show when the overlay is hidden");

        const auto loop=select_tab("Loop");
        check(loop.find("Buffer before IN (s)")<loop.find("Buffer after OUT (s)") && loop.find("Playback stays within the track.")!=std::string::npos,
              "Loop must explain both buffers in playback order");
        for(const auto* input:{"##start-buffer","##end-buffer"}) {
            ImGui::ActivateItemByID(ImHashStr("+",0,option_body(options)->GetID(input))); render(session);
        }
        check(persisted().loop_before==1.5f && persisted().loop_after==1.5f &&
              session.snapshot().loop_before==1.5f && session.snapshot().loop_after==1.5f,"both buffers must apply to the current session");
        close_options();
        training::Session waiting;
        check(open_options(waiting).find("Buffer before IN")!=std::string::npos,"reopening without a track must restore the last tab");
        select_tab("General");
        ImGui::SetWindowSize("###Preference",{350,220});
        render(session); render(session);
        auto* compact_body=option_body(options);
        check(compact_body->ScrollMax.y>0 && options->ScrollMax.y==0,"a short window must scroll the page body only");
        const auto footer_edge=compact_body->Pos.y+compact_body->Size.y;
        ImGui::SetScrollY(compact_body,compact_body->ScrollMax.y); render(session);
        check(compact_body->Scroll.y>0 && compact_body->Pos.y+compact_body->Size.y==footer_edge &&
              footer_edge<options->InnerClipRect.Max.y-ImGui::GetFrameHeight(),"scrolling must leave room for the fixed footer");
        ImGui::SetWindowSize("###Preference",{520,300}); render(session); render(session);

        activate_option("##language");
        ImGuiWindow* combo{};
        for(auto* window:ImGui::GetCurrentContext()->Windows)
            if(window->Active && std::string_view(window->Name).starts_with("##Combo_")) combo=window;
        check(combo!=nullptr,"language selector must open");
        ImGui::ActivateItemByID(combo->GetID("中文")); render(session);
        check(persisted().language==training::i18n::Language::Chinese,"selecting Chinese must save immediately");
        const auto chinese=render(session);
        for(const char* expected:{"训练大师","偏好设置","通用","语言","判定监视器","循环","播放控制","移调","立即结束","曲目 ID"})
            check(chinese.find(expected)!=std::string::npos,"Chinese UI must translate tabs, options and training controls");
        check(ImGui::FindWindowByName("###Training Master")==panel && ImGui::FindWindowByName(training::i18n::label("Preference"))==options,
              "switching languages must preserve both windows");
        check(select_tab("Chart").find("小节")!=std::string::npos,"chart settings must retain translated units");
        const auto chinese_monitor=select_tab("Judgement Monitor");
        for(const auto* label:{"计数","判定名","EARLY / LATE","平均分布差","超大 200%"})
            check(chinese_monitor.find(label)!=std::string::npos,"monitor settings must support Chinese");
        close_options();
        // English IDs must remain usable for translated controls.
        session.begin(track,true); render(session);
        activate_transport(session,"Enable training for this track"); session.tick(0,true,backend);
        activate_transport(session,"Fix Lane Speed"); session.tick(0,true,backend);
        check(session.snapshot().lane_speed_locked,"translated controls must submit the same training command");
        ImGui::ActivateItemByID(ImHashStr(training::i18n::label("About"),0,menu));
        const auto chinese_about=render(session);
        check(chinese_about.find("关于训练大师")!=std::string::npos && chinese_about.find("第三方许可证")!=std::string::npos &&
              chinese_about.find("Permission is hereby granted")!=std::string::npos,"About must translate its UI and preserve the original license");
        const std::string build_date=training::about::build_date;
        check(build_date.empty() || (build_date.size()==16 && build_date[4]=='-' && build_date[7]=='-' && build_date[10]==' ' && build_date[13]==':' &&
              std::all_of(build_date.begin(),build_date.end(),[](char c){return (c>='0' && c<='9') || c=='-' || c==' ' || c==':';})),
              "build date must use YYYY-MM-DD HH:MM");
        auto check_version=[&](const std::string& text,const std::string& name,const std::string& date_label) {
            if (build_date.empty()) {
                check(training::about::version[0] && text.find(name+" "+training::about::version)!=std::string::npos,
                      "Release About must show the DLL version");
                check(text.find(date_label)==std::string::npos,"Release About must omit the build date");
            } else {
                check(!training::about::version[0] && text.find(date_label+" "+build_date)!=std::string::npos,
                      "CI About must show the build date without a version number");
            }
        };
        check_version(chinese_about,"训练大师","构建日期");
        check(chinese_about.find("Build by Takanashi Ryo")!=std::string::npos &&
              chinese_about.find("Close Beta")==std::string::npos && chinese_about.find("Copyright (c) Takanashi Ryo")==std::string::npos,
              "About must show the build credit without the beta or project copyright line");
        auto* about=ImGui::FindWindowByName(training::i18n::label("About Training Master"));
        check(about!=nullptr,"translated About window must exist");
        ImGui::ActivateItemByID(about->GetID(training::i18n::label("Close"))); render(session);
        training::set_overlay_failed(true);
        const auto chinese_failure=render(session);
        check(chinese_failure.find("训练功能不可用，请查看 trainingmaster.log。")!=std::string::npos &&
              chinese_failure.find("未找到 Hook 入口！")==std::string::npos &&
              chinese_failure.find("曲目 ID")==std::string::npos && has_color(IM_COL32(255,51,51,255)),
              "hook failure must display the short, localized error instead of training controls");
        training::set_overlay_failed(false);
        training::Session idle;
        check(render(idle).find("请选择一首曲目以开始训练。")!=std::string::npos,"idle status must be localized");
        idle.set_access(training::TrainingAccess::UnsupportedMode,restricted_backend);
        const auto restricted_chinese=render(idle);
        check(restricted_chinese.find("只有Normal或Premium Time下可开启训练")!=std::string::npos &&
              restricted_chinese.find("播放控制")==std::string::npos && restricted_chinese.find("曲目 ID")==std::string::npos &&
              restricted_chinese.find("立即结束")==std::string::npos && has_color(IM_COL32(255,255,0,255)),
              "blocked modes must show the exact yellow Chinese warning without training content");
        auto english=training::preferences().snapshot(); english.language=training::i18n::Language::English;
        check(training::preferences().save(english,config_error),"language must switch back to English");
        const auto restored=render(session);
        check(restored.find("Finish Immediately")!=std::string::npos && restored.find("Training Master")!=std::string::npos &&
              ImGui::FindWindowByName("###Training Master")==panel,"English labels must restore without changing the window identity");
        ImGui::ActivateItemByID(ImHashStr(training::i18n::label("About"),0,menu));
        const auto english_about=render(session);
        check_version(english_about,"Training Master","Build date");
        auto* english_about_window=ImGui::FindWindowByName(training::i18n::label("About Training Master"));
        check(english_about_window!=nullptr,"English About window must exist");
        ImGui::ActivateItemByID(english_about_window->GetID(training::i18n::label("Close"))); render(session);
        training::set_overlay_failed(true);
        only_message(render(session),"Training is unavailable. See trainingmaster.log.");
        std::filesystem::remove(config); ImGui::DestroyContext(); std::cout<<"Overlay hook-failure status scenarios passed\n"; return 0;
    } catch (const std::exception& error) {
        std::error_code cleanup_error; std::filesystem::remove(config,cleanup_error);
        ImGui::DestroyContext(); std::cerr<<error.what()<<'\n'; return 1;
    }
}
