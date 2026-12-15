#include "ui/judgement_monitor.hpp"
#include <cmath>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <cstring>
void check(bool b,const char* message) { if(!b) throw std::runtime_error(message); }
void check_timing_scale() {
    using namespace training::judgement_monitor;
    const auto tick=[](unsigned column,float offset,TimingWindow window=TimingWindow::Standard) {
        return tick_position({{},offset,column,window});
    };
    check(tick(0,-.233333334f)==-10 && tick(1,-.133333325f)==-8 &&
          tick(2,-.0416666642f)==-4 && tick(3,-.0208333321f)==-1 &&
          std::abs(tick(3,0.f))<.00001f && tick(4,.0208333358f)==1 &&
          tick(5,.0416666679f)==4 && tick(5,.133333340f)==8 && tick(6,.2f)==10,
          "native timing boundaries must land on the edges of the matching grade");
    check(tick(1,-.080f)<-4 && tick(2,-.080f,TimingWindow::WideFx)>-4 && tick(2,-.080f,TimingWindow::WideFx)<-1,
          "the same early offset can be NEAR on BT and CRITICAL on flagged FX");
    constexpr auto head=TimingWindow::HoldHead;
    check(tick(3,-.133333325f,head)==-1 && tick(3,-.080f,head)<0 && tick(3,0,head)==0 &&
          tick(3,.050f,head)==.5f && tick(3,.100f,head)==1,"hold timing must use both halves of its native window");
    check(tick(3,-.015f)<tick(3,-.002f) && tick(3,.005f)<tick(3,.015f),
          "distinct offsets in a single grade must keep their order");
    check(opacity(0.f)==1 && opacity(.1f)<1 && opacity(.1f)>opacity(.3f) &&
          opacity(.3f)>opacity(.5f) && opacity(.5f)>0 && opacity(.66f)==0,
          "timing marks must fade smoothly and expire in wall-clock time");
}
int main() {
    using namespace training::judgement_monitor;
    try {
        check_timing_scale();
        set_available(true); reset();
        for(unsigned id=1;id<=10;++id) record(id,0.f,false);
        auto s=snapshot();
        check(s.counts==std::array<std::uint64_t,7>{1,1,1,3,1,1,2},"native judgment categories");
        record(4,-.010f,true);
        s=snapshot();
        check(s.average_ms<0 && std::abs(s.absolute_average_ms-10.)<.001,"early timing has negative signed mean and positive overall magnitude");
        record(6,.030f,true);
        record(10,.200f,true); record(5,0.f,false);
        record(4,std::numeric_limits<float>::quiet_NaN(),true);
        s=snapshot();
        check(s.timed_hits==2 && std::abs(s.average_ms-10.)<.001 && std::abs(s.absolute_average_ms-20.)<.001,"signed and absolute means use real button timings only");
        check(s.next_press==2 && s.recent[0].offset==-.010f && s.recent[1].offset==.030f &&
              s.recent[1].time>=s.recent[0].time,"keep both timed presses, excluding ticks, misses and invalid offsets");
        std::array<unsigned char,40> native{};
        unsigned kind=3,note_type=1; float offset=-.012f;
        std::memcpy(native.data(),&kind,4); std::memcpy(native.data()+8,&offset,4);
        std::memcpy(native.data()+28,&note_type,4); native[24]=native[32]=1;
        observe_native(reinterpret_cast<std::uintptr_t>(native.data()));
        s=snapshot();
        check(s.counts[2]==2 && s.timed_hits==3 && std::abs(s.average_ms-8./3.)<.001 && std::abs(s.absolute_average_ms-52./3.)<.001,
              "native press metadata and signed delta are decoded without changing the record");
        native[32]=2; observe_native(reinterpret_cast<std::uintptr_t>(native.data()));
        check(snapshot().timed_hits==3,"non-button ticks do not affect average press timing");
        native[32]=1;
        const auto result=reinterpret_cast<std::uintptr_t>(native.data());
        observe_native(result,0,0,true);
        check(snapshot().next_press==3 && snapshot().counts[2]==4,"automatic chips count without flashing");
        // ButtonNote +24 and +28 come from different constructor arguments.
        // Keep them independent of the type and family fields in JudgeResult.
        struct ButtonNote {
            unsigned char prefix[24]{};
            int fx_flag{};
            float position{};
        } button;
        const auto object=reinterpret_cast<std::uintptr_t>(&button);
        const auto note=reinterpret_cast<std::uintptr_t>(&object);
        auto chip=[&](unsigned lane,int flag,float position,float delta) {
            button.fx_flag=flag;
            button.position=position;
            std::memcpy(native.data()+20,&lane,4);
            std::memcpy(native.data()+8,&delta,4);
            const auto index=snapshot().next_press;
            observe_native(result,0,note);
            return snapshot().recent[index];
        };
        for(unsigned lane:{5u,6u}) {
            const auto ordinary=chip(lane,0,1.f,-.032f);
            const auto wide=chip(lane,1,0.f,-.080f);
            check(ordinary.window==TimingWindow::Standard && wide.window==TimingWindow::WideFx,
                  "FX timing must follow the chart flag at ButtonNote +24 regardless of the float at +28");
            check(tick_position(ordinary)<-2.5f && tick_position(wide)>-3.f && tick_position(wide)<-2.f,
                  "ordinary and wide FX presses must interpolate within their native CRITICAL bands");
        }
        const auto index=snapshot().next_press;
        observe_native(result,0,1);
        check(snapshot().next_press==index+1 && snapshot().recent[index].window==TimingWindow::Standard,
              "a missing FX flag must not discard an otherwise valid press");
        check(chip(1,1,1.f,-.032f).window==TimingWindow::Standard,"BT chips use the standard interval");
        observe_native(0); observe_native(1);
        reset();
        auto hold=[&](unsigned lane_id,unsigned index,unsigned type,float delta,bool automatic=false,unsigned grade=5) {
            std::memcpy(native.data(),&grade,4);
            std::memcpy(native.data()+8,&delta,4);
            std::memcpy(native.data()+16,&index,4);
            std::memcpy(native.data()+20,&lane_id,4);
            std::memcpy(native.data()+28,&type,4);
            observe_native(result,0,0,automatic);
        };
        for(unsigned key=1;key<=6;++key) {
            hold(key,0,2,key<=4?-.080f:.060f);
            hold(key,1,2,.002f);
            hold(key,2,3,0.f);
        }
        hold(1,0,2,.01f,true);
        hold(2,0,2,.100f,false,10);
        hold(3,0,3,0.f);
        native[32]=2;
        hold(4,0,2,.015f);
        s=snapshot();
        check(s.next_press==6 && s.timed_hits==6 && s.counts[3]==21 && s.counts[6]==1,
              "only the head of each BT and FX hold flashes while all native judgments count");
        check(s.recent[0].window==TimingWindow::HoldHead && s.recent[5].window==TimingWindow::HoldHead &&
              s.recent[0].offset==-.080f && s.recent[5].offset==.060f && std::abs(s.average_ms+100./3.)<.001,
              "use signed hold head offsets and exclude later ticks, automatic heads, misses and lasers");
        reset();
        record(4,-.010f,true,10.f);
        record(6,.030f,true,20.f);
        restore(15.f);
        s=snapshot();
        check(s.counts[3]==1 && s.timed_hits==1 && std::abs(s.average_ms+10.)<.001,
              "rewinding between two hits restores the earlier judgment and timing");
        check(s.next_press==0 && s.recent[0].time==std::chrono::steady_clock::time_point{},
              "seeking must not restore or replay an old timing flash");
        check(std::abs(s.absolute_average_ms-10.)<.001,"rewind restores absolute timing mean");
        restore(30.f);
        check(snapshot().counts[3]==1,"forward seek cannot resurrect discarded judgments");
        record(2,.020f,true,20.f);
        check(snapshot().counts[1]==1 && snapshot().counts[3]==1 && snapshot().timed_hits==2,
              "replaying a note replaces its discarded judgment without accumulation");
        restore(20.f);
        check(snapshot().timed_hits==2,"same-position refresh preserves judgments at the cursor");
        set_colors_swapped(true); set_s_critical_enabled(false);
        restore(19.f); restore(15.f);
        s=snapshot();
        check(s.timed_hits==1 && s.colors_swapped && !s.s_critical_enabled && s.available,
              "reverse frames restore history while preserving live display settings");
        restore(9.f);
        check(snapshot().timed_hits==0 && snapshot().counts==std::array<std::uint64_t,7>{},
              "rewind before the first hit clears all judgment data");
        restore(std::numeric_limits<float>::quiet_NaN());
        record(10,0.f,false,12.f); restore(0.f);
        check(snapshot().counts[6]==0,"rewind also removes automatic misses");
        record(1,0.f,false,10.f); reset(); restore(20.f);
        check(snapshot().counts==std::array<std::uint64_t,7>{},"track reset discards judgment history");
        reset(); record(4,-.010f,true); record(6,.010f,true); s=snapshot();
        check(std::abs(s.average_ms)<.001 && std::abs(s.absolute_average_ms-10.)<.001,
              "equal early and late timings cancel in signed mean but retain overall magnitude");
        set_colors_swapped(true); reset(); s=snapshot();
        check(s.colors_swapped,"reset must preserve the current game color setting");
        set_s_critical_enabled(false); reset();
        check(!snapshot().s_critical_enabled,"reset must preserve the effective S-CRITICAL setting");
        set_s_critical_enabled(true);
        set_colors_swapped(false);
        check(s.available && s.timed_hits==0 && s.average_ms==0 && s.absolute_average_ms==0 && s.counts==std::array<std::uint64_t,7>{},"reset clears data and preserves availability");
        for(std::size_t i=0;i<s.recent.size()+1;++i) record(6,.0001f*static_cast<float>(i),true);
        s=snapshot();
        check(s.next_press==1 && s.recent[0].offset>s.recent.back().offset && s.timed_hits==s.recent.size()+1,
              "new presses replace the oldest trail without losing cumulative stats");
        std::cout<<"Judgement Monitor tests passed\n"; return 0;
    } catch(const std::exception& e) { std::cerr<<e.what()<<'\n'; return 1; }
}
