#include "ui/preferences.hpp"
#include <algorithm>
#include <charconv>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <limits>
#include <locale>
#include <optional>
#include <sstream>
#include <string_view>

namespace training {
namespace {
std::string trim(std::string_view text) {
    const auto a=text.find_first_not_of(" \t\r\n");
    return a==text.npos?std::string{}:std::string(text.substr(a,text.find_last_not_of(" \t\r\n")-a+1));
}
std::string lower(std::string text) {
    for(auto& c:text) if(c>='A' && c<='Z') c=static_cast<char>(c-'A'+'a');
    return text;
}
bool number(std::string_view text,float& value) {
    float parsed{};
    const auto result=std::from_chars(text.data(),text.data()+text.size(),parsed);
    if(result.ec!=std::errc{} || result.ptr!=text.data()+text.size() || !std::isfinite(parsed) || parsed<0) return false;
    value=parsed; return true;
}
bool integer(std::string_view text,int& value,int minimum,int maximum) {
    int parsed{};
    const auto result=std::from_chars(text.data(),text.data()+text.size(),parsed);
    if(result.ec!=std::errc{} || result.ptr!=text.data()+text.size() || parsed<minimum || parsed>maximum) return false;
    value=parsed; return true;
}
bool boolean(const std::string& text,bool& value) {
    const auto token=lower(text);
    if(token!="true" && token!="false") return false;
    value=token=="true";
    return true;
}
constexpr struct {
    JudgementMonitorSize size;
    std::string_view token;
} judgement_monitor_sizes[]{
    {JudgementMonitorSize::Default,"default"},
    {JudgementMonitorSize::Large,"big"},
    {JudgementMonitorSize::ExtraLarge,"exbig"}
};
std::string_view monitor_size_token(JudgementMonitorSize size) {
    for(const auto& preset:judgement_monitor_sizes) if(preset.size==size) return preset.token;
    return {};
}
std::optional<JudgementMonitorSize> parse_monitor_size(const std::string& text) {
    const auto token=lower(text);
    for(const auto& preset:judgement_monitor_sizes) if(preset.token==token) return preset.size;
    return std::nullopt;
}
std::string key_token(unsigned key) {
    if(key==VK_INSERT) return "Insert";
    if((key>='A' && key<='Z') || (key>='0' && key<='9')) return std::string(1,static_cast<char>(key));
    if(key>=VK_F1 && key<=VK_F24) return "F"+std::to_string(key-VK_F1+1);
    std::ostringstream out; out<<"0x"<<std::uppercase<<std::hex<<key; return out.str();
}
bool parse_key(std::string_view text,unsigned& value) {
    const auto token=lower(trim(text));
    unsigned key{};
    if(token=="insert") key=VK_INSERT;
    else if(token.size()==1 && token[0]>='a' && token[0]<='z') key=static_cast<unsigned>(token[0]-'a'+'A');
    else if(token.size()==1 && token[0]>='0' && token[0]<='9') key=static_cast<unsigned>(token[0]);
    else {
        const bool function=token.starts_with('f');
        const bool hex=token.starts_with("0x");
        std::string_view digits=token;
        if(function) digits.remove_prefix(1);
        if(hex) digits.remove_prefix(2);
        const auto result=std::from_chars(digits.data(),digits.data()+digits.size(),key,hex?16:10);
        if(result.ec!=std::errc{} || result.ptr!=digits.data()+digits.size()) return false;
        if(function) { if(key<1 || key>24) return false; key+=VK_F1-1; }
    }
    if(!valid_overlay_key(key)) return false;
    value=key; return true;
}
bool parse_hotkey(std::string_view text,OverlayHotkey& value) {
    OverlayHotkey parsed;
    for(auto split=text.find('+'); split!=text.npos; split=text.find('+')) {
        const auto modifier=lower(trim(text.substr(0,split)));
        bool* enabled;
        if(modifier=="ctrl") enabled=&parsed.ctrl;
        else if(modifier=="alt") enabled=&parsed.alt;
        else if(modifier=="shift") enabled=&parsed.shift;
        else return false;
        if(*enabled) return false;
        *enabled=true;
        text.remove_prefix(split+1);
    }
    if(!parse_key(text,parsed.key)) return false;
    value=parsed;
    return true;
}
std::string hotkey_token(const OverlayHotkey& key) {
    std::string result;
    if(key.ctrl) result+="Ctrl+";
    if(key.alt) result+="Alt+";
    if(key.shift) result+="Shift+";
    return result+key_token(key.key);
}
bool valid(const Preferences& p) {
    return std::isfinite(p.loop_before) && p.loop_before>=0 && std::isfinite(p.loop_after) && p.loop_after>=0 &&
        std::isfinite(p.background_opacity) && p.background_opacity>=0 && p.background_opacity<=1 &&
        p.chart_column_measures>=1 && p.chart_column_measures<=12 &&
        (p.language==i18n::Language::English || p.language==i18n::Language::Chinese) && valid_overlay_key(p.hotkey.key);
}
}
bool valid_overlay_key(unsigned key) {
    return key==VK_BACK || key==VK_TAB || key==VK_RETURN || key==VK_PAUSE || key==VK_CAPITAL ||
        (key>=VK_SPACE && key<=VK_DOWN) || (key>=VK_SNAPSHOT && key<=VK_HELP) ||
        (key>='0' && key<='9') || (key>='A' && key<='Z') || (key>=VK_NUMPAD0 && key<=VK_DIVIDE) ||
        (key>=VK_F1 && key<=VK_F24) || key==VK_NUMLOCK || key==VK_SCROLL ||
        (key>=VK_OEM_1 && key<=VK_OEM_3) || (key>=VK_OEM_4 && key<=VK_OEM_8) || key==VK_OEM_102;
}
std::string hotkey_name(const OverlayHotkey& key) {
    std::string result;
    if(key.ctrl) result+="Ctrl + ";
    if(key.alt) result+="Alt + ";
    if(key.shift) result+="Shift + ";
    const auto scan=MapVirtualKeyW(key.key,MAPVK_VK_TO_VSC);
    LONG bits=static_cast<LONG>(scan<<16);
    if(key.key==VK_INSERT || key.key==VK_DELETE || (key.key>=VK_PRIOR && key.key<=VK_DOWN) || key.key==VK_NUMLOCK || key.key==VK_DIVIDE) bits|=1<<24;
    wchar_t name[128]{};
    if(GetKeyNameTextW(bits,name,128)>0) {
        const auto count=WideCharToMultiByte(CP_UTF8,0,name,-1,nullptr,0,nullptr,nullptr);
        std::string utf8(static_cast<std::size_t>(count),0);
        if(count>0) { WideCharToMultiByte(CP_UTF8,0,name,-1,utf8.data(),count,nullptr,nullptr); utf8.pop_back(); result+=utf8; }
        else result+=key_token(key.key);
    } else result+=key_token(key.key);
    return result;
}
Preferences PreferencesStore::snapshot() const { std::lock_guard lock(mutex_); return value_; }
bool PreferencesStore::debug_logging() const { std::lock_guard lock(mutex_); return debug_logging_.value_or(false); }
bool PreferencesStore::load(const std::filesystem::path& path,std::string& error) {
    std::lock_guard lock(mutex_); error.clear(); path_.clear(); value_={};
    debug_logging_.reset();
    std::error_code ec;
    const bool exists=std::filesystem::exists(path,ec);
    if(ec) { error="Cannot inspect trainingmaster.ini"; return false; }
    if(!exists) return true;
    std::ifstream input(path,std::ios::binary);
    if(!input) { error="Cannot read trainingmaster.ini"; return false; }
    std::string line,section; bool first=true,ok=true;
    while(std::getline(input,line)) {
        if(first && line.starts_with("\xef\xbb\xbf")) line.erase(0,3);
        first=false;
        const auto comment=line.find_first_of(";#"); if(comment!=line.npos) line.resize(comment);
        line=trim(line); if(line.empty()) continue;
        if(line.front()=='[' && line.back()==']') {
            section=lower(trim(std::string_view(line).substr(1,line.size()-2)));
            continue;
        }
        const auto split=line.find('='); if(split==line.npos) continue;
        const auto key=lower(trim(std::string_view(line).substr(0,split)));
        const auto text=trim(std::string_view(line).substr(split+1)); bool field=true;
        if(section=="loop" && key=="startbufferseconds") field=number(text,value_.loop_before);
        else if(section=="loop" && key=="endbufferseconds") field=number(text,value_.loop_after);
        else if(section=="overlay" && key=="toggle") field=parse_hotkey(text,value_.hotkey);
        else if(section=="overlay" && key=="language") {
            const auto language=lower(text);
            field=language=="en" || language=="zh-cn";
            if(field) value_.language=language=="en"?i18n::Language::English:i18n::Language::Chinese;
        }
        else if(section=="overlay" && key=="opacity") {
            float opacity=value_.background_opacity;
            field=number(text,opacity) && opacity<=1;
            if(field) value_.background_opacity=opacity;
        }
        else if(section=="judgementmonitor") {
            if(key=="alwaysshow") field=boolean(text,value_.always_show_judgement_monitor);
            else if(key=="size") {
                const auto size=parse_monitor_size(text);
                field=size.has_value();
                if(field) value_.judgement_monitor_size=*size;
            }
            else if(key=="counts") field=boolean(text,value_.show_judgement_counts);
            else if(key=="judgenames") field=boolean(text,value_.show_judgement_band_names);
            else if(key=="earlylate") field=boolean(text,value_.show_early_late);
            else if(key=="averageoffset") field=boolean(text,value_.show_average_offset);
        }
        else if(section=="chartview" && key=="column")
            field=integer(text,value_.chart_column_measures,1,12);
        else if(section=="chartview" && key=="followplayback") field=boolean(text,value_.follow_playback);
        else if(section=="dev" && key=="debug") {
            bool enabled{};
            field=boolean(text,enabled);
            if(field) debug_logging_=enabled;
        }
        if(!field) { ok=false; error="Invalid INI setting: "+section+"."+key+" (using default/previous valid value)"; }
    }
    if(input.bad()) { error="Cannot finish reading trainingmaster.ini"; return false; }
    path_=path;
    return ok;
}
bool PreferencesStore::write(const Preferences& value,std::string& error) {
    auto temporary=path_; temporary+=L".tmp."+std::to_wstring(GetCurrentProcessId());
    {
        std::ofstream out(temporary,std::ios::binary|std::ios::trunc);
        out.imbue(std::locale::classic());
        out<<"; Training Master preferences. Changes in Preference are saved immediately.\n"
           <<"[Overlay]\n"
           <<"; Toggle accepts Insert, A-Z, 0-9, F1-F24 or a Windows virtual-key code (0xNN).\n"
           <<"; Use + to join optional Ctrl, Alt or Shift modifiers to the key (e.g. Ctrl+Alt+Shift+F9).\n"
           <<"Toggle="<<hotkey_token(value.hotkey)
           <<"\nLanguage="<<(value.language==i18n::Language::Chinese?"zh-CN":"en")
           <<"\nOpacity="<<std::fixed<<std::setprecision(2)<<value.background_opacity
           <<std::defaultfloat<<std::setprecision(std::numeric_limits<float>::max_digits10)
           <<"\n\n[Loop]\nStartBufferSeconds="<<value.loop_before<<"\nEndBufferSeconds="<<value.loop_after
           <<"\n\n[JudgementMonitor]\nAlwaysShow="<<(value.always_show_judgement_monitor?"true":"false")
           <<"\nSize="<<monitor_size_token(value.judgement_monitor_size)
           <<"\nCounts="<<(value.show_judgement_counts?"true":"false")
           <<"\nJudgeNames="<<(value.show_judgement_band_names?"true":"false")
           <<"\nEarlyLate="<<(value.show_early_late?"true":"false")
           <<"\nAverageOffset="<<(value.show_average_offset?"true":"false")
           <<"\n\n[ChartView]\nColumn="<<value.chart_column_measures
           <<"\nFollowPlayback="<<(value.follow_playback?"true":"false")<<'\n';
        if(debug_logging_.has_value())
            out<<"\n[Dev]\ndebug="<<(*debug_logging_?"true":"false")<<'\n';
        out.flush();
        if(!out) { out.close(); DeleteFileW(temporary.c_str()); error="Cannot write trainingmaster.ini"; return false; }
    }
    // Only replace an existing INI, even if it was removed after startup.
    if(!ReplaceFileW(path_.c_str(),temporary.c_str(),nullptr,0,nullptr,nullptr)) {
        const auto code=GetLastError(); DeleteFileW(temporary.c_str());
        error="Cannot save trainingmaster.ini (Windows error "+std::to_string(code)+")"; return false;
    }
    return true;
}
bool PreferencesStore::save(const Preferences& value,std::string& error) {
    std::lock_guard lock(mutex_); error.clear();
    if(!valid(value)) { error="Buffers must be non-negative, opacity must be 0-1, column count must be 1-12 measures; choose a valid keyboard key"; return false; }
    if(monitor_size_token(value.judgement_monitor_size).empty()) {
        error="Invalid Judgement Monitor size";
        return false;
    }
    auto saved=value;
    saved.background_opacity=static_cast<float>(std::round(static_cast<double>(value.background_opacity)*100.0)/100.0);
    if(!path_.empty() && !write(saved,error)) return false;
    value_=saved; return true;
}
PreferencesStore& preferences() { static PreferencesStore store; return store; }
bool initialize_preferences(HMODULE module,std::string& error) {
    wchar_t path[32768]{};
    const auto size=GetModuleFileNameW(module,path,32768);
    if(!size || size>=32768) { error="Cannot locate trainingmaster.ini"; return false; }
    return preferences().load(std::filesystem::path(path).parent_path()/L"trainingmaster.ini",error);
}
}
