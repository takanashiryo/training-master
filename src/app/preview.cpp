#include "ui/overlay.hpp"
#include "ui/preferences.hpp"
#include "ui/judgement_monitor.hpp"
#include "platform/log.hpp"
#include <imgui.h>
#include <imgui_internal.h>
#include <imgui_impl_dx9.h>
#include <imgui_impl_win32.h>
#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <shellapi.h>
#include <string>

namespace {
IDirect3DDevice9* device{};
D3DPRESENT_PARAMETERS present{};
class SimulatedGame final : public training::Backend {
public:
    float position{}, speed{1}; bool paused{}, finished{},reversing{};
    bool pause(bool value) override { paused=value; return true; }
    bool seek(float seconds) override { position=seconds; return true; }
    bool rate(float value) override { speed=value; return true; }
    bool finish() override { finished=true; return true; }
    bool reverse(bool value) override { reversing=value; return true; }
    bool sync_reverse_chart(float value) override { position=value; return true; }
    bool seek_chart(float value) override { position=value; return true; }
    bool lane_speed(bool,training::LaneSpeedScope) override { return true; }
    bool gauge(const training::GaugeConfig&) override { return true; }
};
std::shared_ptr<const training::Chart> demo_chart() {
    auto chart=std::make_shared<training::Chart>();
    for (unsigned i=0;i<300;++i) {
        const float time=1.f+i*.48f;
        chart->notes.push_back({time,time+(i%5==0?1.2f:0.f),i%6});
        if (i%4==0) chart->notes.push_back({time,time,(i+2)%6});
    }
    for (unsigned i=0;i<26;++i) {
        const float start=2.f+i*5.5f;
        training::ChartLaser laser{i%2};
        for (unsigned j=0;j<7;++j) laser.points.push_back({start+j*.5f,(j%3)*.5f,0,j>=4});
        // Duplicate-time knots exercise visible vertical slams.
        laser.points.insert(laser.points.begin()+3,{start+1.f,.95f,0,false});
        chart->lasers.push_back(std::move(laser));
    }
    chart->tempos={{0,120},{60,180},{100,90}};
    float time=0;
    unsigned beat=0;
    for(unsigned measure=0;time<150;++measure) {
        chart->measures.push_back({time,measure});
        // Simulate both a changing BPM and a 3/4 section.
        const unsigned count=measure>=32 && measure<40?3:4;
        for(unsigned b=0;b<count;++b) {
            chart->beats.push_back({time,beat++});
            const float bpm=time>=100?90.f:time>=60?180.f:120.f;
            const float next=time>=100?1e6f:time>=60?100.f:60.f;
            const float end=time+60.f/bpm;
            time=end<=next?end:next+(1.f-(next-time)*bpm/60.f)*60.f/(next==60?180.f:90.f);
        }
    }
    chart->timing=training::MusicalTimeline::build(chart->measures,chart->beats,chart->tempos);
    return chart;
}
// Song 2304's MAXIMUM chart uses constant 4/4 timing and 48 ticks per beat.
// Read the sampled laser tracks, not the additional ORIGINAL control points.
std::shared_ptr<training::Chart> preview_chart(const std::filesystem::path& path) {
    std::ifstream file(path);
    auto chart=std::make_shared<training::Chart>();
    std::string line,section;
    float beat_seconds=0;
    unsigned measures=0;
    while(std::getline(file,line)) {
        if(line.empty()) continue;
        if(line.front()=='#') { section=line; continue; }
        if(section=="#BPM INFO") {
            std::istringstream row(line);
            std::string start;
            float bpm{};
            if(!(row>>start>>bpm) || start!="001,01,00" || bpm<1 || bpm>1000) return {};
            beat_seconds=60.f/bpm;
            continue;
        }
        const bool end=section=="#END POSITION";
        if(!end && !(section.size()==7 && section.starts_with("#TRACK") && section[6]>='1' && section[6]<='8')) continue;
        std::istringstream row(line);
        unsigned bar,beat,tick;
        char a,b;
        if(!(row>>bar>>a>>beat>>b>>tick) || a!=',' || b!=',' || !bar || bar>1000 ||
           !beat || beat>4 || tick>=48 || !beat_seconds) return {};
        if(end) { measures=bar-1; continue; }
        const float time=((bar-1)*4+beat-1+tick/48.f)*beat_seconds;
        const unsigned track=section[6]-'0';
        if(track==1 || track==8) {
            float position;
            unsigned type,spin,filter,range;
            if(!(row>>position>>type>>spin>>filter>>range)) return {};
            const unsigned side=track==1?0:1;
            if(type==1) chart->lasers.push_back({side});
            if(chart->lasers.empty() || chart->lasers.back().side!=side) return {};
            chart->lasers.back().points.push_back({time,position,0,range==2});
        } else {
            constexpr unsigned lanes[]{4,0,1,2,3,5}; // FX-L, BT-A..D, FX-R
            unsigned length;
            if(!(row>>length)) return {};
            chart->notes.push_back({time,time+length*beat_seconds/48.f,lanes[track-2]});
        }
    }
    if(!measures || chart->notes.empty() || chart->lasers.empty()) return {};
    std::stable_sort(chart->notes.begin(),chart->notes.end(),[](auto& a,auto& b){return a.start<b.start;});
    chart->tempos={{0,60.f/beat_seconds}};
    chart->last_time=measures*4*beat_seconds;
    for(unsigned i=0;i<=measures*4;++i) {
        chart->beats.push_back({i*beat_seconds,i});
        if(i%4==0) chart->measures.push_back({i*beat_seconds,i/4});
    }
    chart->timing=training::MusicalTimeline::build(chart->measures,chart->beats,chart->tempos);
    return chart;
}
bool load_preview_song(training::Track& track) {
    std::filesystem::path root=TRAINING_PREVIEW_CONTENTS;
    int count{};
    if(auto args=CommandLineToArgvW(GetCommandLineW(),&count)) {
        for(int i=1;i<count;++i) {
            const std::wstring_view arg(args[i]);
            if(arg.starts_with(L"--contents=")) root=arg.substr(11);
        }
        LocalFree(args);
    }
    const std::string path="data/music/2304_unisonnadays_miini/2304_unisonnadays_miini_5m.vox";
    auto chart=preview_chart(root/path);
    if(!chart) return false;
    training::SongCatalog catalog;
    std::string error;
    if(!catalog.load(root,error)) training::log(training::LogLevel::Warn,error);
    track.music_id=2304;
    track.difficulty=4;
    track.chart="/"+path;
    track.info=catalog.lookup(track.music_id,track.difficulty,track.chart);
    track.duration=chart->last_time;
    track.preview=chart;
    training::log(training::LogLevel::Info,"Loaded preview song 2304 (MAXIMUM)");
    return true;
}
LRESULT CALLBACK proc(HWND w,UINT m,WPARAM a,LPARAM b) {
    bool used=false; training::input_imgui(w,m,a,b,used);
    if (m==WM_DESTROY) { PostQuitMessage(0); return 0; }
    if (m==WM_SIZE && device && a!=SIZE_MINIMIZED) {
        present.BackBufferWidth=LOWORD(b); present.BackBufferHeight=HIWORD(b);
        training::invalidate_imgui_device_objects();
        if (SUCCEEDED(device->Reset(&present))) ImGui_ImplDX9_CreateDeviceObjects();
    }
    if (used) return 1;
    return DefWindowProcW(w,m,a,b);
}
bool screenshot(const std::filesystem::path& path) {
    IDirect3DSurface9 *back{},*copy{};
    if (FAILED(device->GetBackBuffer(0,0,D3DBACKBUFFER_TYPE_MONO,&back))) return false;
    D3DSURFACE_DESC desc{}; back->GetDesc(&desc);
    bool ok=SUCCEEDED(device->CreateOffscreenPlainSurface(desc.Width,desc.Height,desc.Format,D3DPOOL_SYSTEMMEM,&copy,nullptr));
    if (ok) ok=SUCCEEDED(device->GetRenderTargetData(back,copy));
    if (ok) {
        D3DLOCKED_RECT data{};
        ok=SUCCEEDED(copy->LockRect(&data,nullptr,D3DLOCK_READONLY));
        if (ok) {
            BITMAPFILEHEADER file{}; BITMAPINFOHEADER info{};
            info.biSize=sizeof(info); info.biWidth=static_cast<LONG>(desc.Width);
            info.biHeight=-static_cast<LONG>(desc.Height); info.biPlanes=1; info.biBitCount=32;
            info.biCompression=BI_RGB; info.biSizeImage=desc.Width*desc.Height*4;
            file.bfType=0x4d42; file.bfOffBits=sizeof(file)+sizeof(info); file.bfSize=file.bfOffBits+info.biSizeImage;
            std::ofstream out(path,std::ios::binary);
            out.write(reinterpret_cast<const char*>(&file),sizeof(file)); out.write(reinterpret_cast<const char*>(&info),sizeof(info));
            for (UINT row=0;row<desc.Height;++row) out.write(static_cast<const char*>(data.pBits)+row*data.Pitch,desc.Width*4);
            ok=out.good(); copy->UnlockRect();
        }
    }
    if(copy) copy->Release(); back->Release(); return ok;
}
// Exercise the same menu and tabs as the game and capture each settled page.
bool preview_options_frame(unsigned frame,bool compact) {
    if(frame==1) {
        auto* panel=ImGui::FindWindowByName("###Training Master");
        if(!panel) return false;
        const auto menu=panel->GetID("##MenuBar");
        ImGui::ActivateItemByID(ImHashStr(training::i18n::label("Preference"),0,menu));
    }
    if(frame<4) return true;
    constexpr const char* tabs[]{"General","Chart","Judgement Monitor","Loop"};
    const unsigned page=(frame-4)/5;
    if(page>=std::size(tabs)) return true;
    auto* options=ImGui::FindWindowByName("###Preference");
    if(!options || !options->Active) return false;
    if(frame==4 && compact) ImGui::SetWindowSize("###Preference",{350,220});
    if((frame-4)%5==0)
        ImGui::ActivateItemByID(ImHashStr(training::i18n::label(tabs[page]),0,options->GetID("option-tabs")));
    if((frame-4)%5==3) return screenshot(std::string("options-")+tabs[page]+".bmp");
    return true;
}
}
int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,LPWSTR command,int) {
    using training::LogLevel;
    const bool smoke=std::wstring(command).find(L"--smoke")!=std::wstring::npos;
    const bool smoke_reset=std::wstring(command).find(L"--smoke-reset")!=std::wstring::npos;
    const bool premium=std::wstring(command).find(L"--premium-time")!=std::wstring::npos;
    const bool narrow=std::wstring(command).find(L"--narrow")!=std::wstring::npos;
    const bool compact=std::wstring(command).find(L"--compact")!=std::wstring::npos;
    const bool options_preview=std::wstring(command).find(L"--smoke-options")!=std::wstring::npos;
    const bool monitor_preview=std::wstring_view(command).find(L"--no-judgement-monitor")==std::wstring_view::npos;
    const bool loop_off=std::wstring(command).find(L"--loop-off")!=std::wstring::npos;
    const bool repeat=std::wstring(command).find(L"--repeat")!=std::wstring::npos;
    const bool automatic=std::wstring(command).find(L"--autoplay")!=std::wstring::npos;
    const bool reverse=std::wstring(command).find(L"--reverse")!=std::wstring::npos;
    const bool paused_preview=std::wstring(command).find(L"--paused")!=std::wstring::npos;
    const bool entry_preview=std::wstring(command).find(L"--entry-rewind")!=std::wstring::npos;
    std::string config_error;
    const bool preferences_loaded=training::initialize_preferences(nullptr,config_error);
    training::open_log(nullptr,training::preferences().debug_logging());
    training::log(LogLevel::Info,"Training Master preview starting");
    training::log(LogLevel::Debug,"Debug logging enabled");
    if (!preferences_loaded) training::log(LogLevel::Warn,config_error);
    else training::log(LogLevel::Debug,"Preview preferences initialized from trainingmaster.ini or defaults");
    WNDCLASSW wc{}; wc.hInstance=instance; wc.lpfnWndProc=proc; wc.lpszClassName=L"TrainingMasterPreview";
    RegisterClassW(&wc);
    auto window_language=training::preferences().snapshot().language;
    const auto window_title=[](training::i18n::Language language) {
        return language==training::i18n::Language::Chinese?L"训练大师":L"Training Master";
    };
    const bool compact_canvas=options_preview && compact;
    const int window_width=compact_canvas?800:(narrow?1080:1360);
    auto window=CreateWindowW(wc.lpszClassName,window_title(window_language),WS_OVERLAPPEDWINDOW,
        CW_USEDEFAULT,CW_USEDEFAULT,window_width,compact_canvas?480:900,nullptr,nullptr,instance,nullptr);
    if (!window) {
        training::debug_log("Preview CreateWindowW failed; Windows error=%lu",GetLastError());
        training::log(LogLevel::Error,"Could not create the preview window");
        return 1;
    }
    auto* api=Direct3DCreate9(D3D_SDK_VERSION);
    if (!api) { training::log(LogLevel::Error,"Could not initialize Direct3D9 in the preview"); return 1; }
    present.Windowed=TRUE; present.SwapEffect=D3DSWAPEFFECT_DISCARD;
    present.hDeviceWindow=window; present.BackBufferFormat=D3DFMT_X8R8G8B8;
    present.PresentationInterval=D3DPRESENT_INTERVAL_ONE;
    const auto device_status=api->CreateDevice(D3DADAPTER_DEFAULT,D3DDEVTYPE_HAL,window,D3DCREATE_SOFTWARE_VERTEXPROCESSING,&present,&device);
    training::debug_log("Preview CreateDevice: HRESULT=0x%08lX",static_cast<unsigned long>(device_status));
    if (FAILED(device_status)) { training::log(LogLevel::Error,"Could not create the preview Direct3D9 device"); return 2; }
    if (!training::init_imgui(window,device)) { training::log(LogLevel::Error,"Could not initialize the preview interface"); return 3; }
    training::log(LogLevel::Info,"Training Master preview ready");
    training::show_overlay(true);
    training::Session session;
    const auto options=training::preferences().snapshot();
    session.set_loop_buffers(options.loop_before,options.loop_after);
    training::Track track;
    if(!load_preview_song(track)) {
        training::log(LogLevel::Warn,"Preview chart 2304 unavailable; using simulated track. Set --contents=<game contents>.");
        track={"/data/music/preview/preview_4i.vox",1001,3,150.f};
        track.preview=demo_chart();
        auto info=std::make_shared<training::SongInfo>();
        info->title="Training Preview / 練習用サンプル"; info->artist="Simulated track"; info->difficulty="INFINITE  Lv. 18.0";
        track.info=info;
    }
    track.native_quick_finish=premium; track.autoplay_ready=true; track.song_visuals_ready=true;
    track.camera_ready=true;
    track.lane_speed_ready=true; track.gauge_ready=true;
    auto silent=std::make_shared<training::PcmClip>(); silent->samples.resize(2,0.f);
    track.reverse_audio=std::make_shared<training::ReverseAsset>(silent);
    session.begin(std::move(track),true);
    SimulatedGame game;
    if (entry_preview) {
        game.position=90.f; session.tick(90.f,false,game);
        session.submit({session.snapshot().generation,training::Action::Enable});
    } else if (smoke) {
        session.submit({session.snapshot().generation,training::Action::Enable});
        // Exercise consecutive drag samples while keeping the same final seek target.
        session.submit({session.snapshot().generation,training::Action::Seek,30.f});
        session.submit({session.snapshot().generation,training::Action::Seek,32.f});
        session.submit({session.snapshot().generation,training::Action::SetIn,24.f});
        session.submit({session.snapshot().generation,training::Action::SetOut,48.f});
        session.submit({session.snapshot().generation,training::Action::SetLoop,loop_off?0.f:1.f});
        session.submit({session.snapshot().generation,training::Action::SetRate,.75f});
    }
    if (std::wstring(command).find(L"--gauge")!=std::wstring::npos) {
        session.submit({session.snapshot().generation,training::Action::SetGaugeEnabled,1.f});
        session.submit({session.snapshot().generation,training::Action::SetGaugeType,5.f});
        session.submit({session.snapshot().generation,training::Action::SetGaugeInitial,65.f});
    }
    if (automatic) session.submit({session.snapshot().generation,training::Action::SetAutoplay,1.f});
    if (repeat) session.submit({session.snapshot().generation,training::Action::SetRepeat,1.f});
    if (reverse) session.submit({session.snapshot().generation,training::Action::Reverse});
    if (paused_preview) session.submit({session.snapshot().generation,training::Action::Pause});
    ShowWindow(window,SW_SHOWDEFAULT);
    auto last=std::chrono::steady_clock::now();
    auto next_press=last;
    unsigned press_index=0;
    if(monitor_preview) training::judgement_monitor::set_available(true);
    unsigned frames{}; bool done=false, saved=!smoke || options_preview;
    while (!done) {
        MSG message{};
        while (PeekMessageW(&message,nullptr,0,0,PM_REMOVE)) {
            if (message.message==WM_QUIT) done=true;
            TranslateMessage(&message); DispatchMessageW(&message);
        }
        if (done) break;
        const auto language=training::preferences().snapshot().language;
        if(language!=window_language) { window_language=language; SetWindowTextW(window,window_title(language)); }
        const auto now=std::chrono::steady_clock::now();
        const float elapsed=std::chrono::duration<float>(now-last).count();
        if (!game.paused) game.position+=elapsed*game.speed*(game.reversing?-1.f:1.f);
        last=now;
        session.tick(game.position,game.paused,game,elapsed);
        if(monitor_preview && (smoke ? frames==3 || frames==9 || frames==15 : now>=next_press)) {
            constexpr struct { unsigned kind; float offset; } presses[]{
                {2,-.082f},{7,.031f},{4,-.006f},{6,.014f},{8,.057f},{1,-.160f},{3,-.036f}
            };
            const auto press=presses[press_index++%std::size(presses)];
            training::judgement_monitor::record(press.kind,press.offset,true,game.position);
            next_press=now+std::chrono::milliseconds(210);
        }
        if (game.finished) { session.result_blocked(); session.end(game); game.finished=false; }
        if(compact) ImGui::SetWindowSize("###Training Master",{780,400});
        device->Clear(0,nullptr,D3DCLEAR_TARGET,D3DCOLOR_XRGB(12,16,27),1,0);
        if (SUCCEEDED(device->BeginScene())) { training::frame_imgui(session); device->EndScene(); }
        if (smoke && entry_preview && frames==0) saved=screenshot(std::filesystem::current_path()/L"entry-start.bmp");
        if (options_preview) saved=preview_options_frame(frames,compact) && saved;
        else if (smoke && frames==15) saved=screenshot(std::filesystem::current_path()/L"preview.bmp");
        if (smoke_reset && frames==10) {
            training::invalidate_imgui_device_objects();
            if (FAILED(device->Reset(&present))) return 5;
            ImGui_ImplDX9_CreateDeviceObjects();
        }
        const auto hr=device->Present(nullptr,nullptr,nullptr,nullptr);
        if (hr==D3DERR_DEVICELOST && device->TestCooperativeLevel()==D3DERR_DEVICENOTRESET) {
            training::invalidate_imgui_device_objects();
            if (SUCCEEDED(device->Reset(&present))) ImGui_ImplDX9_CreateDeviceObjects();
        }
        if (smoke) {
            ++frames;
            if (!entry_preview && frames>=30) done=true;
            else if (entry_preview && frames>=30 && !session.snapshot().rewinding) {
                const auto state=session.snapshot();
                saved=saved && state.position==0.f && state.paused &&
                    screenshot(std::filesystem::current_path()/L"entry-end.bmp");
                done=true;
            } else if (entry_preview && frames>=600) return 6;
        }
        Sleep(5);
    }
    training::shutdown_imgui();
    device->Release(); api->Release(); DestroyWindow(window); UnregisterClassW(wc.lpszClassName,instance);
    return saved?0:4;
}
