#include "ui/judgement_monitor.hpp"
#include "ui/preferences.hpp"
#include <imgui.h>
#include <imgui_internal.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <mutex>
#include <utility>
#include <vector>

namespace training::judgement_monitor {
namespace {
std::mutex mutex;
Snapshot state;
struct Entry { float position; Totals totals; };
std::vector<Entry> history;
void restore_locked(float position) {
    while(!history.empty() && history.back().position>position) history.pop_back();
    static_cast<Totals&>(state)=history.empty()?Totals{}:history.back().totals;
    state.recent={};
    state.next_press=0;
}
}
void set_available(bool value) { std::lock_guard lock(mutex); state.available=value; }
void set_colors_swapped(bool value) { std::lock_guard lock(mutex); state.colors_swapped=value; }
void set_s_critical_enabled(bool value) { std::lock_guard lock(mutex); state.s_critical_enabled=value; }
void reset() { std::lock_guard lock(mutex); history.clear(); restore_locked(0.f); }
void restore(float position) {
    if(!std::isfinite(position)) return;
    std::lock_guard lock(mutex); restore_locked(position);
}
void record(unsigned kind,float offset,bool input,float position,TimingWindow window) {
    if(kind<1 || kind>10 || !std::isfinite(position)) return;
    const unsigned column=kind==1?0:kind==2?1:kind==3?2:
        kind<=6?3:kind==7?4:kind==8?5:6;
    std::lock_guard lock(mutex);
    if(!history.empty() && history.back().position>position) restore_locked(position);
    ++state.counts[column];
    if(input && kind!=10 && std::isfinite(offset)) {
        state.recent[state.next_press]={std::chrono::steady_clock::now(),offset,column,window};
        state.next_press=(state.next_press+1)%state.recent.size();
        const double milliseconds=static_cast<double>(offset)*1000.;
        ++state.timed_hits;
        const auto count=static_cast<double>(state.timed_hits);
        state.average_ms+=(milliseconds-state.average_ms)/count;
        state.absolute_average_ms+=(std::fabs(milliseconds)-state.absolute_average_ms)/count;
    }
    history.push_back({position,state});
}
namespace {
// Preserve a separate faulting frame: Clang SEH cannot protect loads in the
// same frame as __try, even though MSVC accepts the original inline form.
__declspec(noinline) bool wide_fx_note(std::uintptr_t note) {
    // ButtonNote copies the chart's FX flag to +28 (see src/native/judgement-monitor.md).
    const auto button=*reinterpret_cast<const std::uintptr_t*>(note);
    return button && *reinterpret_cast<const int*>(button+28)!=0;
}
__declspec(noinline) void observe_native_unchecked(std::uintptr_t result,float position,std::uintptr_t note,bool automatic) {
    if(!result) return;
    const auto kind=*reinterpret_cast<const unsigned*>(result);
    const auto delta=*reinterpret_cast<const float*>(result+8);
    const bool button=!automatic && *reinterpret_cast<const unsigned char*>(result+24)==1 &&
        *reinterpret_cast<const unsigned char*>(result+32)==1;
    const auto type=button?*reinterpret_cast<const unsigned*>(result+28):0u;
    // LongButtonNote can reuse type 2 on later ticks. Only point zero is
    // the head, for both BT and FX. Every tick still contributes to the totals.
    const bool head=type==2 && *reinterpret_cast<const unsigned*>(result+16)==0;
    auto window=head?TimingWindow::HoldHead:TimingWindow::Standard;
    if(type==1 && kind==3 && note) {
        const auto lane=*reinterpret_cast<const unsigned*>(result+20);
        if(lane==5 || lane==6) {
            // Optional timing metadata must never cost the monitor a judgement.
            __try { if(wide_fx_note(note)) window=TimingWindow::WideFx; }
            __except(EXCEPTION_EXECUTE_HANDLER) {}
        }
    }
    record(kind,delta,type==1 || head,position,window);
}
}
void observe_native(std::uintptr_t result,float position,std::uintptr_t note,bool automatic) {
    __try { observe_native_unchecked(result,position,note,automatic); }
    __except(EXCEPTION_EXECUTE_HANDLER) {}
}
Snapshot snapshot() { std::lock_guard lock(mutex); return state; }

namespace {
constexpr ImU32 error=IM_COL32(255,73,49,255),near_color=IM_COL32(101,231,247,255);
constexpr ImU32 critical=IM_COL32(255,244,157,255),s_critical=IM_COL32(255,233,42,255);
struct Band {
    const char* label;
    ImU32 color;
};
constexpr Band bands[]{
    {"ERROR",error},{"NEAR",near_color},{"CRITICAL",critical},{"S-CRITICAL",s_critical},
    {"CRITICAL",critical},{"NEAR",near_color},{"ERROR",error}
};
constexpr float edges[]{-10,-8,-4,-1,1,4,8,10};
// Signed seconds from the native ButtonNote tables. Preserve the asymmetric
// float endpoints. The native column, not a rounded millisecond value, wins.
constexpr float limits[]{-.233333334f,-.133333325f,-.0416666642f,-.0208333321f,
                         .0208333358f,.0416666679f,.133333340f};
ImU32 tint(ImU32 color,float alpha) {
    return ImGui::GetColorU32(color,alpha);
}
void centered_text(float center,float top,ImU32 color,const char* text) {
    ImGui::SetCursorScreenPos({std::round(center-ImGui::CalcTextSize(text).x*.5f),std::round(top)});
    ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(color),"%s",text);
}
void draw_footer(const Snapshot& stats,const Preferences& options,ImVec2 origin,float width) {
    constexpr ImVec4 red{1.f,.42f,.58f,1.f},blue{.33f,.70f,1.f,1.f};
    const auto early=stats.colors_swapped?blue:red,late=stats.colors_swapped?red:blue;
    if(options.show_early_late) {
        constexpr auto late_label="LATE (+)";
        ImGui::SetCursorScreenPos(origin);
        ImGui::TextColored(early,"(-) EARLY");
        ImGui::SetCursorScreenPos({origin.x+width-ImGui::CalcTextSize(late_label).x,origin.y});
        ImGui::TextColored(late,"%s",late_label);
    }
    if(!options.show_average_offset) return;
    char average[32],magnitude[32];
    std::snprintf(average,sizeof(average),"%+.1f",stats.average_ms);
    std::snprintf(magnitude,sizeof(magnitude)," ± %.1f ms",stats.absolute_average_ms);
    constexpr auto label="Avg. ";
    const float text_width=ImGui::CalcTextSize(label).x+ImGui::CalcTextSize(average).x+ImGui::CalcTextSize(magnitude).x;
    ImGui::SetCursorScreenPos({std::round(origin.x+(width-text_width)*.5f),origin.y});
    const auto color=stats.average_ms<0?early:stats.average_ms>0?late:ImGui::GetStyleColorVec4(ImGuiCol_Text);
    ImGui::TextUnformatted(label);
    ImGui::SameLine(0,0);
    ImGui::TextColored(color,"%s",average);
    ImGui::SameLine(0,0);
    ImGui::TextUnformatted(magnitude);
}
}

float tick_position(const Press& press) {
    const auto i=press.column;
    // The observed chip table ends in an automatic miss. Keep the late
    // ERROR endpoint for native variants which deliver a timed kind 9.
    if(i>=6) return edges[7];
    // Successful hold heads all have native kind 5. Scale the two halves
    // separately so that zero stays centered in the asymmetric window.
    if(i==3 && press.window==TimingWindow::HoldHead)
        return std::clamp(press.offset/(press.offset<0.f?-limits[1]:.100f),-1.f,1.f);
    const float left=i==2 && press.window==TimingWindow::WideFx?limits[1]:limits[i];
    const float fraction=std::clamp((press.offset-left)/(limits[i+1]-left),0.f,1.f);
    return std::lerp(edges[i],edges[i+1],fraction);
}

float opacity(float age_seconds) {
    const float t=std::clamp((age_seconds-.045f)/.605f,0.f,1.f);
    return (1.f-t)*(1.f-t)*(1.f+2.f*t);
}

namespace {
constexpr float width_in_lines=42.f,default_top=16.f,padding_y=6.f;
struct Layout {
    float scale,line,label_top,bar_center,footer_top;
    ImVec2 padding,size;
};
Layout layout_for(const Preferences& options) {
    // Fit the largest preset once so all three sizes share the same baseline.
    // ImGui rounds rasterized fonts to pixels. Keep geometry independent of that rounding.
    const float padding_x=ImGui::GetStyle().WindowPadding.x;
    const float base_line=ImGui::GetTextLineHeight();
    const float base_width=width_in_lines*base_line+2*padding_x;
    const float available=std::max(1.f,ImGui::GetIO().DisplaySize.x-16.f);
    constexpr float largest=static_cast<int>(JudgementMonitorSize::ExtraLarge)/100.f;
    const float fit=std::min(1.f,available/(base_width*largest));
    const float scale=fit*static_cast<int>(options.judgement_monitor_size)/100.f;
    const float line=base_line*scale;
    const float label_top=options.show_judgement_counts?1.35f*line:0.f;
    const float bar_center=label_top+(options.show_judgement_band_names?2.f:1.f)*line;
    // Leave the center clear for the zero marker above the average.
    const float footer_top=bar_center+line+(options.show_average_offset?.35f*line:0.f);
    const float footer=(options.show_early_late || options.show_average_offset?1.f:.35f)*line;
    const ImVec2 padding{std::round(padding_x*scale),std::round(padding_y*scale)};
    const ImVec2 size{std::round(base_width*scale),std::ceil(footer_top+footer+2*padding_y*scale)};
    return {scale,line,label_top,bar_center,footer_top,padding,size};
}

void draw_content(const Snapshot& stats,const Preferences& options,const Layout& layout) {
    auto* draw=ImGui::GetWindowDrawList();
    const auto origin=ImGui::GetCursorScreenPos();
    const float width=ImGui::GetContentRegionAvail().x,line=layout.line;
    const float step=(width-line)/20.f;
    const float y=origin.y+layout.bar_center;
    const auto x=[&](float tick) { return origin.x+width*.5f+tick*step; };
    const auto bar=[&](float center,float height,float thickness,ImU32 color) {
        draw->AddRectFilled({center-thickness*.5f,y-height*.5f},{center+thickness*.5f,y+height*.5f},color,thickness*.5f);
    };
    const auto now=std::chrono::steady_clock::now();
    std::array<float,7> strengths{};
    struct Marker { float x,alpha,flash; ImU32 color; };
    std::array<Marker,std::tuple_size_v<decltype(stats.recent)>> markers;
    std::size_t count=0;
    for(std::size_t n=0;n<stats.recent.size();++n) {
        const auto& hit=stats.recent[(stats.next_press+n)%stats.recent.size()];
        if(hit.time==std::chrono::steady_clock::time_point{}) continue;
        const float age=std::chrono::duration<float>(now-hit.time).count();
        const float a=opacity(age);
        if(a<=0.f) continue;
        const bool merged=!stats.s_critical_enabled && hit.column>=2 && hit.column<=4;
        const auto column=merged?3u:hit.column;
        strengths[column]=std::max(strengths[column],a);
        const float flash=std::max(0.f,1.f-age/.14f);
        markers[count++]={x(tick_position(hit)),a,flash,merged?critical:bands[column].color};
    }

    // Use one set of edges for the totals, labels and timing bar. The three
    // middle columns collapse together when S-CRITICAL is disabled.
    const float count_size=ImGui::GetStyle().FontSizeBase*1.32f;
    for(int i=0;i<7;++i) {
        if(!stats.s_critical_enabled && (i==2 || i==4)) continue;
        const bool merged=!stats.s_critical_enabled && i==3;
        const auto band=merged?bands[2]:bands[i];
        const float left=x(edges[merged?2:i]),right=x(edges[merged?5:i+1]);
        const float center=(left+right)*.5f;
        if(options.show_judgement_counts) {
            const auto total=merged?stats.counts[2]+stats.counts[3]+stats.counts[4]:stats.counts[i];
            char value[24];
            std::snprintf(value,sizeof(value),"%llu",static_cast<unsigned long long>(total));
            ImGui::PushFont(nullptr,count_size);
            centered_text(center,origin.y,total?IM_COL32(235,242,248,255):IM_COL32(148,163,175,255),value);
            ImGui::PopFont();
        }
        if(options.show_judgement_band_names) centered_text(center,origin.y+layout.label_top,band.color,band.label);
        draw->AddRectFilled({left,y-.46f*line},{right,y+.46f*line},tint(band.color,.40f+.23f*strengths[i]));
    }
    // Each shared boundary takes the color of the more precise grade.
    for(int i=0;i<(stats.s_critical_enabled?4:3);++i) {
        const float height=(i==0?1.58f:1.10f)*line;
        const float thickness=std::max(1.f,.125f*line);
        for(float tick:{edges[i],-edges[i]})
            bar(x(tick),height,thickness,bands[i].color);
    }
    for(std::size_t i=0;i<count;++i) {
        const auto [center,a,flash,color]=markers[i];
        // A brief bright core makes repeat hits at the same point visible
        // while the previous colored stroke is still fading.
        bar(center,1.84f*line,(.25f+.12f*flash)*line,tint(color,.18f*a+.18f*flash));
        bar(center,1.80f*line,.18f*line,tint(color,.90f*a));
        const float core=std::max(1.f,std::round(.08f*line));
        const float left=std::round(center-core*.5f);
        draw->AddRectFilled({left,y-.87f*line},{left+core,y+.87f*line},tint(IM_COL32_WHITE,std::min(1.f,.55f*a+flash)));
    }
    // Mark zero below the bar so the reference never obscures a hit.
    const float zero=x(0),tip=y+line,half=.22f*line;
    draw->AddTriangleFilled({zero,tip},{zero+half,tip+half*1.4f},{zero-half,tip+half*1.4f},
                            ImGui::GetColorU32(ImGuiCol_TextDisabled));
    draw_footer(stats,options,{x(-10),std::round(origin.y+layout.footer_top)},step*20.f);
}

void place_window(const char* name,ImVec2 size) {
    static ImVec2 default_pos{};
    const auto display=ImGui::GetIO().DisplaySize;
    const auto* window=ImGui::FindWindowByName(name);
    const bool centered=!window || (window->Pos.x==default_pos.x && window->Pos.y==default_pos.y);
    default_pos={std::floor((display.x-size.x)*.5f),default_top};
    if(centered) ImGui::SetNextWindowPos(default_pos);
    else if(size.x!=window->Size.x || size.y!=window->Size.y) {
        ImGui::SetNextWindowPos({std::clamp(window->Pos.x,0.f,std::max(0.f,display.x-size.x)),
                                 std::clamp(window->Pos.y,0.f,std::max(0.f,display.y-size.y))});
    }
    ImGui::SetNextWindowSize(size);
}
}

float default_bottom(const Preferences& options) {
    return default_top+layout_for(options).size.y;
}

void draw(bool playing,bool overlay_visible) {
    const auto options=preferences().snapshot();
    if(!playing || (!overlay_visible && !options.always_show_judgement_monitor)) return;
    const auto stats=snapshot();
    const auto layout=layout_for(options);
    ImGui::PushFont(nullptr,ImGui::GetStyle().FontSizeBase*layout.scale);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,layout.padding);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowMinSize,{1.f,1.f});

    constexpr auto name="##judgement-monitor";
    const auto* unavailable=i18n::text("Judgement Monitor unavailable");
    auto size=layout.size;
    if(!stats.available)
        size={ImGui::CalcTextSize(unavailable).x+2*layout.padding.x,ImGui::GetTextLineHeight()+2*layout.padding.y};
    place_window(name,size);
    ImGui::SetNextWindowBgAlpha(options.background_opacity);
    const auto flags=ImGuiWindowFlags_NoTitleBar|ImGuiWindowFlags_NoScrollbar|ImGuiWindowFlags_NoCollapse|
        ImGuiWindowFlags_NoResize|(overlay_visible?0:ImGuiWindowFlags_NoInputs);
    if(ImGui::Begin(name,nullptr,flags)) {
        if(stats.available) draw_content(stats,options,layout);
        else ImGui::TextDisabled("%s",unavailable);
    }
    ImGui::End();
    ImGui::PopStyleVar(2);
    ImGui::PopFont();
}

bool draw_options(Preferences& value) {
    const auto& style=ImGui::GetStyle();
    const float row_end=ImGui::GetCursorScreenPos().x+ImGui::GetContentRegionAvail().x;
    const auto same_line_if_fits=[&](const char* label) {
        const float width=ImGui::GetFrameHeight()+style.ItemInnerSpacing.x+ImGui::CalcTextSize(i18n::text(label)).x;
        if(ImGui::GetItemRectMax().x+style.ItemSpacing.x+width<=row_end) ImGui::SameLine();
    };
    bool changed=ImGui::Checkbox(i18n::label("Show when the overlay is hidden"),&value.always_show_judgement_monitor);
    ImGui::Spacing();
    ImGui::TextUnformatted(i18n::text("Display"));
    changed|=ImGui::Checkbox(i18n::label("Counts"),&value.show_judgement_counts);
    same_line_if_fits("Judge names");
    changed|=ImGui::Checkbox(i18n::label("Judge names"),&value.show_judgement_band_names);
    same_line_if_fits("EARLY / LATE");
    changed|=ImGui::Checkbox(i18n::label("EARLY / LATE"),&value.show_early_late);
    same_line_if_fits("Average offset");
    changed|=ImGui::Checkbox(i18n::label("Average offset"),&value.show_average_offset);
    ImGui::Spacing();
    ImGui::TextUnformatted(i18n::text("Size"));
    constexpr std::pair<const char*,JudgementMonitorSize> sizes[]{
        {"Default 100%",JudgementMonitorSize::Default},{"Large 150%",JudgementMonitorSize::Large},{"Extra large 200%",JudgementMonitorSize::ExtraLarge}};
    for(const auto& [label,size]:sizes) {
        if(size!=JudgementMonitorSize::Default) same_line_if_fits(label);
        if(ImGui::RadioButton(i18n::label(label),value.judgement_monitor_size==size) && value.judgement_monitor_size!=size) {
            value.judgement_monitor_size=size;
            changed=true;
        }
    }
    return changed;
}
}
