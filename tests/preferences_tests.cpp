#include "ui/preferences.hpp"
#include <fstream>
#include <iostream>
#include <limits>
#include <stdexcept>

namespace {
void check(bool value,const char* text) { if(!value) throw std::runtime_error(text); }
std::string read(const std::filesystem::path& path) {
    std::ifstream input(path,std::ios::binary); return {std::istreambuf_iterator<char>(input),{}};
}
}
int main() {
    using namespace training;
    const auto directory=std::filesystem::temp_directory_path()/(L"training-preferences-配置-"+std::to_wstring(GetCurrentProcessId()));
    try {
        std::filesystem::create_directories(directory);
        const auto path=directory/L"trainingmaster.ini";
        PreferencesStore store; std::string error;
        check(store.load(path,error) && store.snapshot()==Preferences{} && !std::filesystem::exists(path),
              "missing INI must use defaults without creating a file");
        auto session_only=store.snapshot();
        session_only.loop_before=5;
        check(store.save(session_only,error) && store.snapshot()==session_only && !std::filesystem::exists(path),
              "edits without a supplied INI must stay in memory");
        std::filesystem::copy_file(TRAINING_DEFAULT_INI,path);
        check(store.load(path,error) && store.snapshot()==Preferences{} && read(path)==read(TRAINING_DEFAULT_INI),
              "startup must load the packaged INI without rewriting it");
        auto defaults=read(path);
        std::erase(defaults,'\r');
        check(!store.debug_logging() && defaults.find("[Dev]")==std::string::npos,
              "default preferences must omit the development section");
        check(defaults.find("\nOpacity=0.90\n")!=std::string::npos,"default opacity must include the trailing zero");
        check(defaults.find("\n[JudgementMonitor]\nAlwaysShow=false\nSize=default\n"
                            "Counts=true\nJudgeNames=true\nEarlyLate=true\nAverageOffset=true\n")!=std::string::npos,
              "Judgement Monitor defaults must be written in their own INI section");
        check(store.snapshot().background_opacity==.90f,"default background opacity must be 90 percent");
        const auto loop_section=defaults.find("\n[Loop]\nStartBufferSeconds=1\nEndBufferSeconds=1\n");
        check(loop_section!=std::string::npos && defaults.find("\n[Overlay]\n")<loop_section,
              "default INI must write Overlay before Loop with both default buffers");
        check(defaults.find("\nToggle=Insert\n")!=std::string::npos,"default hotkey must be written as a single key");
        check(defaults.find("\n[ChartView]\nColumn=4\nFollowPlayback=true\n")!=std::string::npos,
              "default chart view must write Column and a textual FollowPlayback value");
        auto changed=store.snapshot(); changed.loop_before=0; changed.loop_after=2.75f;
        changed.background_opacity=.37f; changed.chart_column_measures=7; changed.follow_playback=false; changed.always_show_judgement_monitor=true; changed.language=i18n::Language::Chinese;
        changed.judgement_monitor_size=JudgementMonitorSize::Large;
        changed.show_judgement_counts=false;
        changed.show_early_late=false;
        changed.show_average_offset=false;
        changed.hotkey={VK_F9,true,true,true};
        check(store.save(changed,error),"changed preferences must persist");
        PreferencesStore restarted;
        check(restarted.load(path,error) && restarted.snapshot()==changed,"restart must restore zero, fractional delay and chord");
        const auto bytes=read(path);
        check(bytes.find("[Dev]")==std::string::npos,"preference edits must not add an absent debug setting");
        check(bytes.find("\nToggle=Ctrl+Alt+Shift+F9\n")!=std::string::npos &&
              bytes.find("\nCtrl=")==std::string::npos && bytes.find("\nAlt=")==std::string::npos && bytes.find("\nShift=")==std::string::npos,
              "saving a chord must write all modifiers in Toggle");
        check(bytes.find("\nOpacity=0.37\n")!=std::string::npos && bytes.find("\nBackgroundOpacity=")==std::string::npos &&
              bytes.find("\nToggleKey=")==std::string::npos && bytes.find("\nDefaultColumnMeasures=")==std::string::npos,
              "saving must use the current INI keys");
        for(float invalid:{-1.f,std::numeric_limits<float>::quiet_NaN(),std::numeric_limits<float>::infinity()}) {
            auto bad=changed; bad.loop_before=invalid;
            check(!store.save(bad,error) && store.snapshot()==changed && read(path)==bytes,"invalid edits must not alter live/file state");
        }
        auto bad_language=changed; bad_language.language=static_cast<i18n::Language>(99);
        check(!store.save(bad_language,error) && store.snapshot()==changed && read(path)==bytes,"unsupported language must not alter preferences");
        check(bytes.find("\n[JudgementMonitor]\nAlwaysShow=true\nSize=big\n"
                         "Counts=false\nJudgeNames=true\nEarlyLate=false\nAverageOffset=false\n")!=std::string::npos,
              "monitor rows and size must persist independently");
        auto bad_size=changed; bad_size.judgement_monitor_size=static_cast<JudgementMonitorSize>(160);
        check(!store.save(bad_size,error) && store.snapshot()==changed && read(path)==bytes,
              "unsupported monitor presets must preserve preferences");
        check(read(path).find("Language=zh-CN")!=std::string::npos,"Chinese language must persist as zh-CN");
        auto bad=changed; bad.hotkey.key=VK_LBUTTON;
        check(!store.save(bad,error) && store.snapshot()==changed,"mouse buttons cannot become keyboard shortcuts");
        for(float invalid:{-.01f,1.01f,std::numeric_limits<float>::quiet_NaN(),std::numeric_limits<float>::infinity()}) {
            auto bad_opacity=changed; bad_opacity.background_opacity=invalid;
            check(!store.save(bad_opacity,error) && store.snapshot()==changed && read(path)==bytes,
                  "invalid opacity must not alter live/file state");
        }
        check(bytes.find("\nColumn=7\nFollowPlayback=false\n")!=std::string::npos,
              "chart view options must be written to INI");
        for(int invalid:{-1,0,13,100000}) {
            auto bad_column=changed; bad_column.chart_column_measures=invalid;
            check(!store.save(bad_column,error) && store.snapshot()==changed && read(path)==bytes,
                  "invalid column duration must not alter live/file state");
        }
        // Lock the destination to force the real atomic replacement to fail.
        const auto lock=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
        check(lock!=INVALID_HANDLE_VALUE,"fixture must lock INI");
        auto blocked=changed; blocked.loop_before=9;
        const bool saved=store.save(blocked,error); CloseHandle(lock);
        check(!saved && !error.empty() && store.snapshot()==changed && read(path)==bytes,"failed write must retain old file and active values");
        {
            std::ofstream out(path,std::ios::binary|std::ios::trunc);
            out<<"\xef\xbb\xbf[Loop]\nStartBufferSeconds=-5\nEndBufferSeconds=nan\n[Overlay]\nToggle=0x01\nLanguage=invalid\nOpacity=1.1\n"
                 "[JudgementMonitor]\nAlwaysShow=invalid\nSize=invalid\n[ChartView]\nColumn=13\nFollowPlayback=invalid\n";
        }
        PreferencesStore malformed;
        check(!malformed.load(path,error) && malformed.snapshot()==Preferences{},"malformed known values must fall back safely");
        {
            std::ofstream out(path,std::ios::trunc);
            out<<"[Overlay]\nToggleKey=0x7B\nCtrl=1\nAlt=1\nShift=1\nBackgroundOpacity=0.5\n"
                 "AlwaysShowJudgmentCounter=1\nAlwaysShowJudgementCounter=1\n"
                 "JudgmentCounterFontPercent=180\nJudgementCounterFontPercent=200\n"
                 "[JudgementCounter]\nAlwaysShow=true\nSize=exbig\n"
                 "[JudgementMonitor]\nShowCounts=false\nShowBandNames=false\nShowEarlyLate=false\nShowAverageOffset=false\n"
                 "[ChartView]\nDefaultColumnMeasures=6\nDefaultColumnSeconds=12\n";
        }
        check(malformed.load(path,error) && malformed.snapshot()==Preferences{},"obsolete INI keys must be ignored");
        {
            std::ofstream out(path,std::ios::trunc);
            out<<"[Overlay]\nToggle= sHiFt + cTrL + 0XBB ; OEM Plus\n"
                 "[JudgementMonitor]\nAlwaysShow=TRUE\nSize=BIG\n[ChartView]\nFollowPlayback=False\n";
        }
        check(malformed.load(path,error) && malformed.snapshot().hotkey==OverlayHotkey{VK_OEM_PLUS,true,false,true},
              "inline modifiers must accept case and spacing variations");
        check(malformed.snapshot().always_show_judgement_monitor && !malformed.snapshot().follow_playback &&
              malformed.snapshot().judgement_monitor_size==JudgementMonitorSize::Large,
              "textual boolean values and size presets must accept case variations");
        for(const char* invalid:{"Ctrl+","Ctrl++F9","Ctrl+ctrl+F9","Ctrl+0x01","Win+F9","F9+Ctrl"}) {
            { std::ofstream out(path,std::ios::trunc); out<<"[Overlay]\nToggle=Alt+F9\nToggle="<<invalid<<'\n'; }
            check(!malformed.load(path,error) && malformed.snapshot().hotkey==OverlayHotkey{VK_F9,false,true,false},
                  "a malformed chord must preserve the previous valid hotkey");
        }
        for(const char* numeric:{"[JudgementMonitor]\nAlwaysShow=0\n","[JudgementMonitor]\nAlwaysShow=1\n",
                                 "[ChartView]\nFollowPlayback=0\n","[ChartView]\nFollowPlayback=1\n"}) {
            { std::ofstream out(path,std::ios::trunc); out<<numeric; }
            check(!malformed.load(path,error) && malformed.snapshot()==Preferences{},
                  "numeric boolean values must fall back to defaults and report an error");
        }
        for(const char* invalid:{"1.5","nan","0","13"}) {
            { std::ofstream out(path,std::ios::trunc); out<<"[ChartView]\nColumn="<<invalid<<'\n'; }
            check(!malformed.load(path,error) && malformed.snapshot().chart_column_measures==4,"invalid or fractional bar counts must fall back to 4");
        }
        { std::ofstream out(path); out<<"[Overlay]\nOpacity=0.87654\n[Loop]\nStartBufferSeconds=1.23456\n"; }
        check(store.load(path,error) && store.snapshot().background_opacity==.87654f,"legacy opacity precision must still load");
        check(store.save(store.snapshot(),error) && read(path).find("\nOpacity=0.88\n")!=std::string::npos &&
              restarted.load(path,error) && restarted.snapshot()==store.snapshot() && restarted.snapshot().loop_before==1.23456f,
              "saving must round only opacity to two decimal places");
        for(float opacity:{0.f,1.f}) {
            auto boundary=changed; boundary.background_opacity=opacity;
            check(store.save(boundary,error) && read(path).find(opacity==0.f?"\nOpacity=0.00\n":"\nOpacity=1.00\n")!=std::string::npos &&
                  restarted.load(path,error) && restarted.snapshot()==boundary,
                  "fully transparent and opaque values must round-trip");
        }
        for(int measures:{1,12}) {
            auto boundary=changed; boundary.chart_column_measures=measures;
            check(store.save(boundary,error) && restarted.load(path,error) && restarted.snapshot()==boundary,
                  "column duration boundaries must round-trip");
        }
        for(auto language:{i18n::Language::English,i18n::Language::Chinese}) {
            auto localized=changed; localized.language=language;
            check(store.save(localized,error) && restarted.load(path,error) && restarted.snapshot()==localized,"both language choices must round-trip");
        }
        for(bool enabled:{true,false}) {
            const std::string dev_section=enabled?"[Dev]\ndebug=true\n":"[Dev]\ndebug=false\n";
            { std::ofstream out(path,std::ios::binary|std::ios::trunc); out<<dev_section; }
            check(store.load(path,error) && store.debug_logging()==enabled,"explicit debug setting must load");
            check(store.save(changed,error) && read(path).find(dev_section)!=std::string::npos &&
                  restarted.load(path,error) && restarted.debug_logging()==enabled,
                  "preference edits must preserve the explicit debug setting");
        }
        { std::ofstream out(path,std::ios::trunc); out<<"[Overlay]\nToggle=Insert\n"; }
        check(store.load(path,error) && !store.debug_logging() && store.save(changed,error) &&
              read(path).find("[Dev]")==std::string::npos,"reloading must recognize removal of the debug setting");
        check(!hotkey_name(changed.hotkey).empty() && !valid_overlay_key(VK_ESCAPE) && !valid_overlay_key(VK_CONTROL),"key naming and capture restrictions");
        std::filesystem::remove(path);
        check(!store.save(session_only,error) && !std::filesystem::exists(path) && std::filesystem::is_empty(directory),
              "saving must not recreate a removed INI or leave a temporary file");
        std::filesystem::remove_all(directory);
        std::cout<<"INI defaults, Unicode path, persistence, malformed values and failed atomic saves passed\n"; return 0;
    } catch(const std::exception& e) {
        std::error_code ec; std::filesystem::remove_all(directory,ec);
        std::cerr<<e.what()<<'\n'; return 1;
    }
}
