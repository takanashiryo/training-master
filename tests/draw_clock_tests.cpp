#include "game/draw_clock.hpp"
#include "native/profile.hpp"
#include <array>
#include <cmath>
#include <iostream>
#include <stdexcept>

namespace {
using training::draw_clock::Update;

constexpr std::int64_t frame_ns=8'333'333;

template<class T>
T& at(std::uintptr_t address,std::size_t offset) {
    return *reinterpret_cast<T*>(address+offset);
}

template<class T>
std::uintptr_t address(T& value) { return reinterpret_cast<std::uintptr_t>(&value); }

void check(bool condition,const char* message) {
    if(!condition) throw std::runtime_error(message);
}

struct TempoPoint {
    float seconds,bpm;
    std::uint8_t stopped;
    float multiplier,distance;
};
static_assert(sizeof(TempoPoint)==20);

struct Fixture {
    alignas(8) std::array<std::byte,144> draw{};
    alignas(8) std::array<std::byte,32> range{};
    alignas(8) std::array<std::byte,32> tempo{};
    std::array<TempoPoint,3> points{{{0.f,100.f,0,1.f,0.f},
                                      {.125f,200.f,0,.75f,100.f},
                                      {.625f,100.f,1,2.f,700.f}}};
    float calibration=.025f;

    Fixture() {
        at<const float*>(timer(),24)=&calibration;
        at<std::uint8_t>(timer(),40)=1;
        at<std::uintptr_t>(timer(),72)=address(range);
        at<std::uintptr_t>(timer(),88)=address(tempo);
        at<std::uintptr_t>(address(tempo),0)=address(points.front());
        at<std::uintptr_t>(address(tempo),8)=address(points.back())+sizeof(TempoPoint);
    }

    std::uintptr_t timer() { return address(draw); }
    std::int64_t sample() { return at<std::int64_t>(timer(),48); }
    std::int64_t display() { return at<std::int64_t>(timer(),56); }
    float center() { return at<float>(address(range),8); }
};

int original_calls{};
std::uint8_t original_invalidation{};

void __fastcall original_stub(std::uintptr_t draw,float seconds) {
    ++original_calls;
    original_invalidation=at<std::uint8_t>(draw,40);
    if(original_invalidation) {
        const auto ns=static_cast<std::int64_t>(seconds*1'000'000'000.f);
        at<std::int64_t>(draw,48)=ns/frame_ns*frame_ns;
        at<std::int64_t>(draw,56)=at<std::int64_t>(draw,48)+frame_ns;
        at<std::uintptr_t>(draw,128)=0;
        at<std::uint8_t>(draw,40)=0;
    }
    const auto range=at<std::uintptr_t>(draw,72);
    const auto tempo=at<std::uintptr_t>(draw,88);
    const auto* begin=reinterpret_cast<const TempoPoint*>(at<std::uintptr_t>(tempo,0));
    const auto* end=reinterpret_cast<const TempoPoint*>(at<std::uintptr_t>(tempo,8));
    const float calibrated=static_cast<float>(at<std::int64_t>(draw,56))*1e-9f+
        *at<const float*>(draw,24);
    const TempoPoint* current=begin;
    for(auto point=begin;point!=end && point->seconds<=calibrated;++point) current=point;
    const float speed=at<std::uint8_t>(tempo,24)?100.f:current->bpm*current->multiplier;
    at<float>(range,8)=current->distance+(current->stopped?0.f:(calibrated-current->seconds)*8.f*speed);
}

void continuous_motion(Update original) {
    using training::draw_clock::update;
    for(const float rate:{.25f,.5f,1.5f}) {
        Fixture f;
        // Remain in one rolling tempo region for the full 120 Hz replay.
        f.points[2].seconds=2.f;
        constexpr float first=.25f;
        constexpr int frames=120;
        const auto expected_step=static_cast<std::int64_t>(frame_ns*static_cast<double>(rate));
        update(original,f.timer(),first,rate,frame_ns);
        const float first_center=f.center();
        float previous=first_center;
        for(int frame=1;frame<=frames;++frame) {
            const auto song=first+static_cast<float>(frame)*rate/frames;
            update(original,f.timer(),song,rate,frame_ns);
            check(f.center()>previous,"scroll position must advance on every rendered frame at nonstandard rates");
            check(f.display()-f.sample()==expected_step,"DrawTimer lookahead must follow playback rate");
            check(std::fabs(static_cast<double>(f.sample())*1e-9-song)<2.e-7,"display sample must follow the song clock");
            previous=f.center();
        }
        const auto calibrated=first+static_cast<float>(expected_step)*1e-9f+f.calibration;
        check(std::fabs(first_center-(100.f+(calibrated-.125f)*1200.f))<.002f,
              "scroll center must include native timing calibration and the active tempo region");
        check(std::fabs(f.center()-first_center-rate*1200.f)<.002f,"a wall-clock second must cover the configured scroll distance");
        check(f.calibration==.025f && at<const float*>(f.timer(),24)==&f.calibration,"native display calibration must be restored");
        check(at<std::uint8_t>(f.timer(),40)==1,"returning to native timing must cause one resync");
    }
}

void tempo_stop(Update original) {
    using training::draw_clock::update;
    Fixture f;
    update(original,f.timer(),.55f,.5f,frame_ns);
    check(f.center()<700.f,"scroll must approach the stop at the configured rate");
    update(original,f.timer(),.625f,.5f,frame_ns);
    check(f.center()==700.f,"the stopped tempo region must use its fixed distance");
    update(original,f.timer(),.65f,.5f,frame_ns);
    check(f.center()==700.f && f.sample()>625'000'000,"a chart stop must hold the scroll while song time advances");
}

void rate_drop(Update original) {
    using training::draw_clock::update;
    Fixture f;
    update(original,f.timer(),.25f,2.f,frame_ns);
    float previous=f.center();
    for(int frame=1;frame<=30;++frame) {
        update(original,f.timer(),.25f+static_cast<float>(frame)*.25f/120.f,.25f,frame_ns);
        check(f.center()>previous,"lowering the rate during playback must keep notes moving forward");
        previous=f.center();
    }
    check(f.display()-f.sample()==frame_ns/4,"the display must settle to the new lookahead");
}

void native_transport_policy() {
    using training::draw_clock::update;
    Fixture f;
    at<std::uint8_t>(f.timer(),40)=0;
    original_calls=0;
    update(original_stub,f.timer(),0.f,1.f,frame_ns);
    check(original_calls==1 && original_invalidation==0,"normal playback must delegate without forcing a reset");
    update(original_stub,f.timer(),.25f,.5f,frame_ns);
    const auto calls=original_calls;
    update(original_stub,f.timer(),.26f,1.f,frame_ns);
    check(original_calls==calls+1 && original_invalidation==1,"native timing must reset when it takes over again");
    check(at<std::uint8_t>(f.timer(),40)==0,"native reset must clear its flag");
}

void native_motion(HMODULE module) {
    std::string reason;
    if(!training::native::validate(module,reason)) throw std::runtime_error(reason);
    const auto& native=training::native::profile().points;
    const auto base=reinterpret_cast<std::uintptr_t>(module);
    check(native.lane_display_update.rva && native.draw_frame_period.rva,"native DrawTimer update and period must be resolved");
    // The isolated mapping skips game startup, so supply the runtime period.
    at<std::int64_t>(base,native.draw_frame_period.rva)=frame_ns;
    const auto original=reinterpret_cast<Update>(base+native.lane_display_update.rva);
    continuous_motion(original);
    tempo_stop(original);
    rate_drop(original);
}
}

int wmain(int argc,wchar_t** argv) {
    HMODULE module{};
    try {
        if(argc>2) throw std::runtime_error("Usage: training_draw_clock_tests [soundvoltex.dll]");
        continuous_motion(original_stub);
        tempo_stop(original_stub);
        rate_drop(original_stub);
        native_transport_policy();
        if(argc==2) {
            module=LoadLibraryExW(argv[1],nullptr,DONT_RESOLVE_DLL_REFERENCES);
            check(module!=nullptr,"could not map the reference game DLL");
            native_motion(module);
            FreeLibrary(module);
        }
        std::cout<<"DrawTimer playback cadence and native handoff passed\n";
        return 0;
    } catch(const std::exception& error) {
        if(module) FreeLibrary(module);
        std::cerr<<error.what()<<'\n';
        return 1;
    }
}
